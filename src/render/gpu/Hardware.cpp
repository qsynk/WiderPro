#include "Hardware.h"

#include <memory>
#include <algorithm>
#include <QSysInfo>
#include <QSettings>
#include <QDateTime>
#include <QGuiApplication>
#include <QLibrary>
#include <QThread>
#if QT_CONFIG(opengl)
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#endif
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#include <QVulkanFunctions>
#include <QVulkanInstance>
#define WP_VK_PROBE
#endif
#ifdef Q_OS_WIN
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_2.h>
#endif

namespace wp::gpu {
bool softwareRenderer(const QString &name)
{
    for (const auto *tag : { "llvmpipe", "softpipe", "swrast", "swiftshader", "software rasterizer",
             "software renderer", "microsoft basic render", "gdi generic", "lavapipe",
             "warp rasterizer" })
        if (name.contains(QLatin1String(tag), Qt::CaseInsensitive))
            return true;
    return false;
}

QString Adapter::description() const
{
    QStringList parts { api, name };
    if (!vendor.isEmpty())
        parts << vendor;
    if (!driver.isEmpty())
        parts << driver;
    if (software)
        parts << QObject::tr("Software");
    if (maxTexture)
        parts << QObject::tr("Max 2D %1").arg(maxTexture);
    if (dedicated >= 0)
        parts << QObject::tr("Dedicated %1 MiB").arg(dedicated / 1048576);
    if (shared >= 0)
        parts << QObject::tr("Shared %1 MiB").arg(shared / 1048576);
    if (compute)
        parts << QObject::tr("Compute");
    parts << formats;
    return parts.join(" · ");
}
QString Hardware::report() const
{
    QStringList lines;
    for (const auto &a : devices)
        lines << a.description();
    lines << issues;
    return lines.join('\n');
}
bool Hardware::available(const QString &api, bool allowSoftware) const
{
    for (const auto &a : devices)
        if (a.api == api && (allowSoftware || !a.software))
            return true;
    return false;
}
[[maybe_unused]] static QString pci(quint32 id)
{
    return QStringLiteral("Vendor 0x%1").arg(id, 4, 16, QLatin1Char('0'));
}
#if QT_CONFIG(opengl)
static void glProbe(Hardware &h)
{
    if (QOpenGLContext::currentContext()) {
        h.issues << QObject::tr("OpenGL probe skipped during rendering.");
        return;
    }
    QOpenGLContext c;
    if (!c.create())
        return;
    QOffscreenSurface surface;
    surface.setFormat(c.format());
    surface.create();
    if (!surface.isValid() || !c.makeCurrent(&surface))
        return;
    auto *f = c.functions();
    const auto field = [f](GLenum key) {
        return QString::fromLatin1(reinterpret_cast<const char *>(f->glGetString(key)));
    };
    Adapter a { "OpenGL", field(GL_RENDERER), field(GL_VENDOR), field(GL_VERSION) };
    a.software = softwareRenderer(a.name);
    f->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &a.maxTexture);
    const auto version = c.format().version();
    a.compute = version >= (c.isOpenGLES() ? std::pair { 3, 1 } : std::pair { 4, 3 })
        || c.hasExtension("GL_ARB_compute_shader");
    if (!c.isOpenGLES() || version.first >= 3 || c.hasExtension("GL_OES_rgb8_rgba8"))
        a.formats << "RGBA8";
    if (!c.isOpenGLES() && (version.first >= 3 || c.hasExtension("GL_ARB_texture_float")))
        a.formats << "RGBA16F";
    if (!a.name.isEmpty() && a.maxTexture > 0)
        h.devices.append(a);
    c.doneCurrent();
}
#endif

#ifdef WP_VK_PROBE
static void vkProbe(Hardware &h)
{
    QVulkanInstance instance;
    instance.setFlags(QVulkanInstance::NoDebugOutputRedirect);
    if (!instance.create())
        return;
    auto *f = instance.functions();
    uint32_t n = 0;
    auto vk = instance.vkInstance();
    if (f->vkEnumeratePhysicalDevices(vk, &n, nullptr) != VK_SUCCESS || !n || n > 256)
        return;
    QVector<VkPhysicalDevice> devices(n);
    if (f->vkEnumeratePhysicalDevices(vk, &n, devices.data()) != VK_SUCCESS)
        return;
    for (uint32_t i = 0; i < n; ++i) {
        auto device = devices[i];
        VkPhysicalDeviceProperties props { };
        f->vkGetPhysicalDeviceProperties(device, &props);
        Adapter a { "Vulkan", QString::fromUtf8(props.deviceName), pci(props.vendorID),
            QStringLiteral("Driver ID 0x%1").arg(props.driverVersion, 0, 16) };
        a.index = int(i);
        a.id = QString("%1:%2:%3").arg(props.vendorID).arg(props.deviceID).arg(a.name);
        a.maxTexture = int(props.limits.maxImageDimension2D);
        a.software = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU || softwareRenderer(a.name);
        uint32_t count = 0;
        f->vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
        if (!count || count > 1024)
            continue;
        QVector<VkQueueFamilyProperties> queues(count);
        f->vkGetPhysicalDeviceQueueFamilyProperties(device, &count, queues.data());
        bool graphics = false;
        for (const auto &q : queues) {
            graphics |= (q.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            a.compute |= (q.queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
        }
        if (!graphics)
            continue;
        for (auto [format, name] : { std::pair { VK_FORMAT_R8G8B8A8_UNORM, "RGBA8" },
                 std::pair { VK_FORMAT_B8G8R8A8_UNORM, "BGRA8" },
                 std::pair { VK_FORMAT_R16G16B16A16_SFLOAT, "RGBA16F" } }) {
            VkFormatProperties p { };
            f->vkGetPhysicalDeviceFormatProperties(device, format, &p);
            if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)
                a.formats << name;
        }
        h.devices.append(a);
    }
}
#endif
#ifdef Q_OS_WIN
static void dxProbe(Hardware &h)
{
    QLibrary dx("dxgi"), d11("d3d11"), d12("d3d12");
    auto create = reinterpret_cast<decltype(&CreateDXGIFactory1)>(dx.resolve("CreateDXGIFactory1"));
    auto probe = reinterpret_cast<decltype(&D3D11CreateDevice)>(d11.resolve("D3D11CreateDevice"));
    using Probe12 = HRESULT(WINAPI *)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
    auto probe12 = reinterpret_cast<Probe12>(d12.resolve("D3D12CreateDevice"));
    IDXGIFactory1 *factory = nullptr;
    if (!create || FAILED(create(IID_PPV_ARGS(&factory))))
        return;
    for (UINT i = 0; i < 256; ++i) {
        IDXGIAdapter1 *device = nullptr;
        if (FAILED(factory->EnumAdapters1(i, &device)))
            break;
        DXGI_ADAPTER_DESC1 d { };
        if (SUCCEEDED(device->GetDesc1(&d))) {
            Adapter a { "D3D11", QString::fromWCharArray(d.Description), pci(d.VendorId) };
            a.index = int(i);
            a.id = QString("%1:%2:%3:%4")
                       .arg(d.VendorId)
                       .arg(d.DeviceId)
                       .arg(d.SubSysId)
                       .arg(a.name);
            a.dedicated = d.DedicatedVideoMemory;
            a.shared = d.SharedSystemMemory;
            a.software = (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0 || softwareRenderer(a.name);
            D3D_FEATURE_LEVEL level { };
            if (probe
                && SUCCEEDED(probe(device, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                    D3D11_SDK_VERSION, nullptr, &level, nullptr))
                && level >= D3D_FEATURE_LEVEL_10_0) {
                a.compute = level >= D3D_FEATURE_LEVEL_11_0;
                a.maxTexture = a.compute ? 16384 : 8192;
                a.formats << "RGBA8" << "RGBA16F";
                h.devices.append(a);
            }
            if (probe12
                && SUCCEEDED(
                    probe12(device, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
                a.api = "D3D12";
                a.compute = true;
                a.maxTexture = 16384;
                a.formats = QStringList { "RGBA8", "RGBA16F" };
                h.devices.append(a);
            }
        }
        device->Release();
    }
    factory->Release();
}
#endif

Hardware detect()
{
    Hardware h;
    if (!qGuiApp || QThread::currentThread() != qGuiApp->thread()
        || QStringList { "minimal", "offscreen", "vnc" }.contains(
            QGuiApplication::platformName())) {
        h.issues << QObject::tr("Headless or non-GUI context. Using CPU rendering.");
        return h;
    }
#ifdef Q_OS_WIN
    dxProbe(h);
#elif defined(Q_OS_MACOS)
    extern void metalProbe(Hardware &);
    metalProbe(h);
#endif
#ifdef WP_VK_PROBE
    vkProbe(h);
#endif
#if QT_CONFIG(opengl)
    glProbe(h);
#endif
    if (h.devices.isEmpty())
        h.issues << QObject::tr("No supported graphics context detected.");
    return h;
}

namespace {
QString systemKey()
{
    return QSysInfo::prettyProductName() + u' ' + QSysInfo::kernelVersion() + u' ' + QString::fromLatin1(qVersion())
        + u' ' + QGuiApplication::platformName();
}
QSettings *hardwareSettings()
{
    auto *s = new QSettings(QSettings::IniFormat, QSettings::UserScope, "qsynk", "WiderPro");
    s->beginGroup("graphicsCheck");
    return s;
}
} // namespace

Hardware detectForCanvas()
{
    constexpr qint64 kTwoWeeks = 14 * 24 * 3600;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const std::unique_ptr<QSettings> s(hardwareSettings());
    const qint64 asked = s->value("none").toLongLong();
    if (asked && now >= asked && now - asked < kTwoWeeks && s->value("system").toString() == systemKey()) {
        Hardware h;
        h.issues << QObject::tr("No graphics chip was found here lately. Using CPU rendering.");
        return h;
    }
    Hardware h = detect();
    const bool none = std::all_of(h.devices.cbegin(), h.devices.cend(), [](const Adapter &a) { return a.software; });
    if (none && !h.devices.isEmpty()) {
        s->setValue("none", now);
        s->setValue("system", systemKey());
    } else {
        s->remove("none");
    }
    return h;
}

void forgetGraphicsCheck()
{
    const std::unique_ptr<QSettings> s(hardwareSettings());
    s->remove("none");
}
}
