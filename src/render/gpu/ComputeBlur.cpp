#include "ComputeBlur.h"

#include "Presentation.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPointer>
#include <QScopeGuard>
#include <QThread>
// Compute shaders need OpenGL 4.3 and macOS stops at 4.1: it blurs on the CPU.
#if QT_CONFIG(opengl) && !defined(QT_OPENGL_ES_2) && !defined(Q_OS_MACOS)
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#define WP_DESKTOP_GL
#endif

namespace wp::gpu {
#ifdef WP_DESKTOP_GL
namespace {
    // One invocation advances an independent 32-pixel sliding window. Channels
    // stay in memory byte order. For r<=400 the maximum fixed-point product
    // is less than 255*2^24 + 255*801 and fits in an unsigned 32-bit word.
    constexpr char code[] = R"glsl(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0,rgba8ui) readonly uniform uimage2D src;
layout(binding=1,rgba8ui) writeonly uniform uimage2D dst;
uniform int radius;
uniform int vertical;
uniform int samplesUsed;
uniform int dx[21];
uniform int dy[21];
ivec2 pointAt(int pos,int line) {
    return vertical!=0 ? ivec2(line,pos) : ivec2(pos,line);
}
void main() {
    ivec2 dims=imageSize(src);
    if(samplesUsed>0) {
        ivec2 pos=ivec2(gl_GlobalInvocationID.xy);
        if(any(greaterThanEqual(pos,dims))) return;
        uvec4 total=uvec4(0);
        for(int i=0;i<samplesUsed;++i) {
            ivec2 xy=clamp(pos+ivec2(dx[i],dy[i]),ivec2(0),dims-1);
            total+=imageLoad(src,xy);
        }
        imageStore(dst,pos,total/uint(samplesUsed));
        return;
    }
    if(vertical!=0) dims=dims.yx;
    int line=int(gl_GlobalInvocationID.x);
    int start=int(gl_GlobalInvocationID.y)*32;
    if(line>=dims.y || start>=dims.x) return;
    uint inv=(1u<<24)/uint(2*radius+1)+1u;
    uvec4 sum=uvec4(0);
    for(int i=max(0,start-radius);i<=min(start+radius,dims.x-1);++i)
        sum+=imageLoad(src,pointAt(i,line));
    for(int i=start;i<min(start+32,dims.x);++i) {
        imageStore(dst,pointAt(i,line),(sum*inv)>>24u);
        if(i>=radius) sum-=imageLoad(src,pointAt(i-radius,line));
        if(i+radius+1<dims.x) sum+=imageLoad(src,pointAt(i+radius+1,line));
    }
}
)glsl";

    class Kernel : public QObject {
        QOffscreenSurface surface;
        QOpenGLContext context;
        QOpenGLExtraFunctions *gl = nullptr;
        GLuint program = 0;
        GLuint textures[2] { };
        GLuint framebuffer = 0;
        QSize size;
        int limit = 0;
        bool software = true;

        void releaseImages()
        {
            gl->glDeleteTextures(2, textures);
            textures[0] = textures[1] = 0;
            size = { };
        }

    public:
        explicit Kernel(QObject *parent)
            : QObject(parent)
        {
            QSurfaceFormat format;
            format.setVersion(4, 3);
            format.setProfile(QSurfaceFormat::CoreProfile);
            format.setRenderableType(QSurfaceFormat::OpenGL);
            context.setFormat(format);
            if (!context.create() || context.isOpenGLES()
                || context.format().version() < std::pair { 4, 3 })
                return;
            surface.setFormat(context.format());
            surface.create();
            if (!surface.isValid() || !context.makeCurrent(&surface))
                return;
            auto done = qScopeGuard([&] { context.doneCurrent(); });
            gl = context.extraFunctions();
            gl->initializeOpenGLFunctions();
            const auto *renderer = gl->glGetString(GL_RENDERER);
            if (!renderer)
                return;
            software
                = softwareRenderer(QString::fromLatin1(reinterpret_cast<const char *>(renderer)));
            gl->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
            const char *src = code;
            const GLuint shader = gl->glCreateShader(GL_COMPUTE_SHADER);
            gl->glShaderSource(shader, 1, &src, nullptr);
            gl->glCompileShader(shader);
            GLint ok = 0;
            gl->glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
            if (!ok) {
                gl->glDeleteShader(shader);
                return;
            }
            program = gl->glCreateProgram();
            gl->glAttachShader(program, shader);
            gl->glLinkProgram(program);
            gl->glDeleteShader(shader);
            gl->glGetProgramiv(program, GL_LINK_STATUS, &ok);
            if (!ok) {
                gl->glDeleteProgram(program);
                program = 0;
                return;
            }
            gl->glGenFramebuffers(1, &framebuffer);
        }
        ~Kernel() override
        {
            if (gl && context.makeCurrent(&surface)) {
                releaseImages();
                gl->glDeleteFramebuffers(1, &framebuffer);
                if (program)
                    gl->glDeleteProgram(program);
                context.doneCurrent();
            }
        }
        bool run(
            QImage &image, int rx, int ry, int passes, BlurTimings *times, MotionSamples motion)
        {
            const int w = image.width(), h = image.height();
            if (!program || !framebuffer || (software && !times) || w > limit || h > limit
                || !context.isValid() || !context.makeCurrent(&surface))
                return false;
            auto done = qScopeGuard([&] { context.doneCurrent(); });
            QElapsedTimer timer;
            if (times)
                timer.start();
            if (image.size() != size) {
                releaseImages();
                gl->glGenTextures(2, textures);
                for (GLuint tex : textures) {
                    gl->glBindTexture(GL_TEXTURE_2D, tex);
                    gl->glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8UI, w, h);
                }
                if (gl->glGetError() != GL_NO_ERROR) {
                    releaseImages();
                    return false;
                }
                size = image.size();
            }
            gl->glBindTexture(GL_TEXTURE_2D, textures[0]);
            gl->glTexSubImage2D(
                GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, image.constBits());
            if (times) {
                gl->glFinish();
                times->uploadNs = timer.nsecsElapsed();
                timer.restart();
            }
            gl->glUseProgram(program);
            const int samplesLocation = gl->glGetUniformLocation(program, "samplesUsed");
            gl->glUniform1i(samplesLocation, 0);
            int input = 0;
            for (int i = 0; i < passes; ++i)
                for (int axis = 0; axis < 2; ++axis) {
                    const int radius = axis ? ry : rx;
                    if (!radius)
                        continue;
                    gl->glBindImageTexture(
                        0, textures[input], 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA8UI);
                    input = 1 - input;
                    gl->glBindImageTexture(
                        1, textures[input], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8UI);
                    gl->glUniform1i(gl->glGetUniformLocation(program, "radius"), radius);
                    gl->glUniform1i(gl->glGetUniformLocation(program, "vertical"), axis);
                    gl->glDispatchCompute(
                        ((axis ? w : h) + 7) / 8, ((axis ? h : w) + 255) / 256, 1);
                    gl->glMemoryBarrier(
                        GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);
                }
            if (!motion.x.empty()) {
                gl->glBindImageTexture(
                    0, textures[input], 0, GL_FALSE, 0, GL_READ_ONLY, GL_RGBA8UI);
                input = 1 - input;
                gl->glBindImageTexture(
                    1, textures[input], 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8UI);
                const auto n = int(motion.x.size());
                gl->glUniform1i(samplesLocation, n);
                gl->glUniform1iv(gl->glGetUniformLocation(program, "dx[0]"), n, motion.x.data());
                gl->glUniform1iv(gl->glGetUniformLocation(program, "dy[0]"), n, motion.y.data());
                gl->glDispatchCompute((w + 7) / 8, (h + 7) / 8, 1);
                gl->glMemoryBarrier(GL_FRAMEBUFFER_BARRIER_BIT);
            }
            if (times) {
                gl->glFinish();
                times->computeNs = timer.nsecsElapsed();
                timer.restart();
            }
            gl->glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            gl->glFramebufferTexture2D(
                GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[input], 0);
            if (gl->glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
                return false;
            QImage output = image.copy();
            if (output.isNull())
                return false;
            gl->glReadPixels(0, 0, w, h, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, output.bits());
            if (times)
                times->readbackNs = timer.nsecsElapsed();
            if (gl->glGetError() != GL_NO_ERROR || !context.isValid())
                return false;
            image = std::move(output);
            return true;
        }
    };
}
bool computeBlur(
    QImage &image, int rx, int ry, int passes, BlurTimings *times, MotionSamples motion)
{
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance())
        || qGuiApp->thread() != QThread::currentThread() || QOpenGLContext::currentContext()
        || image.isNull() || image.format() != QImage::Format_ARGB32_Premultiplied
        || image.bytesPerLine() != 4LL * image.width() || rx < 0 || ry < 0 || rx > 400 || ry > 400
        || motion.x.size() != motion.y.size() || motion.x.size() > 21
        || (!rx && !ry && motion.x.empty()) || passes < 1 || passes > 3)
        return false;
    static const Options options = Options::load();
    if (!times
        && (!options.enabled || (options.api != "OpenGL" && options.api != "Auto")
            || image.sizeInBytes() < (4 << 20) || (passes < 2 && motion.x.empty())
            || QGuiApplication::platformName() == "offscreen"
            || QGuiApplication::platformName() == "minimal"))
        return false;
    const qint64 budget = options.textureMiB ? options.textureMiB : 192;
    if (2 * image.sizeInBytes() > (budget << 20) / 2)
        return false;
    static QPointer<Kernel> kernel;
    if (!kernel) {
        kernel = new Kernel(qGuiApp);
        QObject::connect(
            qGuiApp, &QCoreApplication::aboutToQuit, kernel.data(), [] { delete kernel.data(); });
    }
    return kernel->run(image, rx, ry, passes, times, motion);
}
#else
bool computeBlur(QImage &, int, int, int, BlurTimings *, MotionSamples)
{
    return false;
}
#endif
}
