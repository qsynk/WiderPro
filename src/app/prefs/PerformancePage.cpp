#include "PreferencesDialog.h"
#include "app/Preferences.h"
#include "io/export/ExportWriters.h"
#include "io/export/VideoEncoding.h"
#include "render/MachineMemory.h"
#include "render/gpu/Presentation.h"
#include "widgets/OptionsForm.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QtConcurrent>

#include <atomic>
#include <memory>

namespace wp {
QWidget *PreferencesDialog::buildPerformance()
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *form = new OptionsForm;
    scroll->setWidget(form);
    auto *prefs = Preferences::instance();
    auto put
        = [prefs](QString key, const QVariant &v) { prefs->setValue("performance/" + key, v); };
    auto opts = gpu::Options::load();
    const auto video = io::VideoChoice::load();
    const bool forced = qEnvironmentVariableIntValue("WIDERPRO_CPU_ONLY") != 0;
    form->addSection(tr("GPU & Performance"));
    form->addNote(tr("Restart WiderPro after changing rendering or cache settings. Video settings "
                     "apply to the next MP4 export."));
    auto *enabled = form->addCheck(tr("Hardware acceleration (off for CPU rendering)"),
        opts.enabled, [put](bool on) { put("enabled", on); });
    enabled->setObjectName("gpuEnabled");
    enabled->setEnabled(!forced);
    auto *api = new QComboBox;
    api->setObjectName("gpuBackend");
    api->addItem(tr("Automatic"), "Auto");
    for (const auto &name : gpu::supportedApis())
        api->addItem(name, name);
    api->setCurrentIndex(std::max(0, api->findData(opts.api)));
    form->addWidget(tr("Canvas backend"), api);
    auto *device = new QComboBox;
    device->setObjectName("gpuDevice");
    form->addWidget(tr("Graphics device"), device);
    form->addNote(tr("Choose Direct3D or Vulkan to select an adapter when available. OpenGL and "
                     "Metal use system selection. Unsupported settings fall back to the CPU."));
    auto *smooth = form->addCheck(
        tr("Smooth the moving preview"), opts.smooth, [put](bool v) { put("smooth", v); });
    auto budget = [&](QString label, QString key, int value) {
        auto *box = new QSpinBox;
        box->setObjectName(key);
        box->setRange(32, 4096);
        box->setSingleStep(32);
        box->setSuffix(tr(" MiB"));
        box->setValue(value);
        form->addWidget(label, box);
        connect(box, &QSpinBox::valueChanged, form, [put, key](int n) { put(key, n); });
        return box;
    };
    auto *automatic
        = form->addCheck(tr("Automatic texture cache budget"), !opts.textureMiB, [](bool) { });
    automatic->setObjectName("autoBudget");
    auto *textures
        = budget(tr("Canvas textures"), "textureMiB", opts.textureMiB ? opts.textureMiB : 192);
    budget(tr("Animation frames (RAM)"), "frameMiB",
        opts.frameMiB ? opts.frameMiB : machine::frameCacheMiB());
    auto inventory = std::make_shared<gpu::Hardware>();
    const auto refresh = [=] {
        const bool on = enabled->isChecked();
        api->setEnabled(on && api->count() > 1);
        smooth->setEnabled(api->isEnabled());
        automatic->setEnabled(on);
        textures->setEnabled(on && !automatic->isChecked());
        QSignalBlocker guard(device);
        device->clear();
        device->addItem(tr("Automatic"), QString());
        for (const auto &a : inventory->devices)
            if (!a.software && a.index >= 0 && a.api == api->currentData().toString())
                device->addItem(a.name, a.id);
        device->setCurrentIndex(
            std::max(0, device->findData(prefs->value("performance/device").toString())));
        device->setEnabled(on && device->count() > 1);
    };
    connect(device, &QComboBox::currentIndexChanged, form,
        [=] { put("device", device->currentData()); });
    connect(api, &QComboBox::currentIndexChanged, form, [=] {
        put("api", api->currentData());
        put("device", QString());
        refresh();
    });
    connect(automatic, &QCheckBox::toggled, form, [=](bool on) {
        put("textureMiB", on ? 0 : textures->value());
        refresh();
    });
    form->addSection(tr("MP4 export"));
    auto *encode = form->addCheck(
        tr("Try hardware video encoding"), video.hardware, [put](bool on) { put("encoding", on); });
    encode->setObjectName("hardwareEncoding");
    encode->setEnabled(!forced);
    const QStringList codecs { "h264", "hevc", "av1" };
    form->addCombo(tr("Codec"), { "H.264", "H.265 (HEVC)", "AV1" },
            int(codecs.indexOf(video.codec)), [put, codecs](int i) { put("codec", codecs.at(i)); })
        ->setObjectName("mp4Codec");
    form->addNote(tr("FFmpeg must support the selected codec. If hardware fails, WiderPro retries "
                     "the same codec in software."));
    form->addSection(tr("Memory"));
    const int frames = opts.frameMiB ? opts.frameMiB : machine::frameCacheMiB();
    auto *memory = form->addNote({});
    memory->setObjectName("memoryUse");
    const auto used = [memory, frames] {
        memory->setText(tr("WiderPro uses %1 MB of the %2 GB in this computer now. Frames held ready for "
                           "playing take at most %3 MB.")
                            .arg(machine::usedBytes() >> 20)
                            .arg(QString::number(double(machine::memoryBytes()) / (1 << 30), 'f', 0))
                            .arg(frames));
    };
    used();
    form->addSection(tr("Diagnostics"));
    auto *log = new QPlainTextEdit;
    log->setObjectName("gpuDiagnostics");
    log->setReadOnly(true);
    log->setMinimumHeight(144);
    form->addFullWidthWidget(log);
    auto *buttons = new QWidget;
    auto *row = new QHBoxLayout(buttons);
    row->setContentsMargins(0, 0, 0, 0);
    auto *probe = new QPushButton(tr("Check video encoders"));
    auto *copy = new QPushButton(tr("Copy diagnostics"));
    row->addWidget(probe);
    row->addWidget(copy);
    form->addFullWidthWidget(buttons);
    form->addStretch();
    // The page asks the driver afresh; so does the next start.
    gpu::forgetGraphicsCheck();
    auto load = [=] {
        used();
        if (enabled->isChecked() && inventory->devices.isEmpty())
            *inventory = gpu::detect();
        refresh();
        log->setPlainText(QStringList { gpu::diagnostic(), inventory->report(), io::lastEncoding(),
            forced ? tr("CPU-only environment override is active.") : QString() }
                .join('\n')
                .trimmed());
    };
    load();
    connect(enabled, &QCheckBox::toggled, form, load);
    connect(copy, &QPushButton::clicked, form,
        [log] { QApplication::clipboard()->setText(log->toPlainText()); });
    auto *watcher = new QFutureWatcher<QString>(form);
    auto stop = std::make_shared<std::atomic_bool>(false);
    connect(form, &QObject::destroyed, [stop] { stop->store(true); });
    connect(probe, &QPushButton::clicked, form, [=] {
        if (watcher->isRunning()) {
            stop->store(true);
            probe->setEnabled(false);
            return;
        }
        stop->store(false);
        probe->setText(tr("Cancel check"));
        const auto exe = io::findFfmpeg();
        watcher->setFuture(QtConcurrent::run(
            [exe, stop] { return io::encoderDiagnostics(exe, [stop] { return stop->load(); }); }));
    });
    connect(watcher, &QFutureWatcher<QString>::finished, form, [=] {
        probe->setEnabled(true);
        probe->setText(tr("Check video encoders"));
        log->appendPlainText(watcher->result());
    });
    return scroll;
}
}
