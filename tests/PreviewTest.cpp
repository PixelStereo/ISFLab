#include "ISFScanner.h"
#include "ShaderPreview.h"
#include "ShaderChecker.h"
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QElapsedTimer>
#include <QThread>
#include <mutex>
#include <vector>

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    if (!app.primaryScreen()) return 77;
    ShaderPreview preview;
    preview.resize(320, 180);
    preview.setPlaying(false);
    QString status;
    bool compiled = false;
    QObject::connect(&preview, &ShaderPreview::status, &app, [&](const QString &text, bool ok) {
        status = text;
        compiled = ok;
    });
    preview.show();
    QTimer::singleShot(250, &app, [&] {
        for (const QString name : {"ColorWave", "Invert", "Crossfade"}) {
            const auto path = QString::fromUtf8(ISFLAB_EXAMPLES) + "/" + name + ".fs";
            QFile file(path);
            if (!file.open(QIODevice::ReadOnly)) qFatal("Example unavailable");
            const auto source = file.readAll();
            preview.load(source, *ISFScanner::header(source), path);
            if (name == "Crossfade") preview.setValue("progress", 0.5);
            if (name == "Invert") preview.setValue("amount", 1.0);
            const auto image = preview.grabFramebuffer();
            if (!compiled || image.isNull()) qFatal("%s: %s", qPrintable(name), qPrintable(status));
            if (image.pixelColor(image.width() / 4, image.height() / 2) ==
                image.pixelColor(image.width() * 3 / 4, image.height() / 2))
                qFatal("%s did not render a spatial gradient", qPrintable(name));
            if (name == "Invert") {
                preview.seek(1.0);
                if (preview.grabFramebuffer() == image) qFatal("The FX test card did not animate");
            }
        }
        preview.setAudioDevice("disabled");
        const QByteArray audio = R"glsl(/*{"INPUTS":[
            {"NAME":"wave","TYPE":"audio","MAX":64},
            {"NAME":"spectrum","TYPE":"audioFFT","MAX":32}
        ]}*/
        void main() {
            gl_FragColor = vec4(IMG_NORM_THIS_PIXEL(wave).r, IMG_NORM_THIS_PIXEL(spectrum).r,
                               (IMG_SIZE(wave).x + IMG_SIZE(spectrum).x) / 255.0, 1.0);
        })glsl";
        preview.load(audio, *ISFScanner::header(audio), {});
        const auto audioImage = preview.grabFramebuffer();
        if (!compiled || audioImage.isNull())
            qFatal("Audio input preview failed: %s", qPrintable(status));
        const auto silence = audioImage.pixelColor(audioImage.width() / 2, audioImage.height() / 2);
        if (qAbs(silence.red() - 128) > 1 || silence.green() != 0 || qAbs(silence.blue() - 96) > 1)
            qFatal("Audio silence or requested texture width is incorrect");

        const QByteArray material = R"glsl(/*{
            "INPUTS":[{"NAME":"speed","TYPE":"float","DEFAULT":0.5},
                      {"NAME":"circlesCount","TYPE":"int","DEFAULT":2},
                      {"NAME":"shape","TYPE":"long","VALUES":["Smooth","In"],"DEFAULT":"In","FLAGS":"generate_as_define"}],
            "GENERATORS":[{"NAME":"phase","TYPE":"time_base","PARAMS":{"speed":"speed"}},
                          {"NAME":"anim","TYPE":"animator","PARAMS":{"speed":"speed","shape":"shape"}}],
            "IMPORTED":[{"NAME":"noiseLUT","PATH":"noiseLUT.png"}],
        }*/
            #define NOISE_TEXTURE_BASED
            #include "MadNoise.glsl"
            flat in mat3 materialTransform;
            vec4 materialColorForPixel(vec2 uv) {
                #ifdef shape_IS_In
                    return vec4(anim, noise(uv * float(circlesCount)) * 0.5 + 0.5, materialTransform[0][0], 1.0);
                #else
                    return vec4(0.0, 0.0, 0.0, 1.0);
                #endif
            })glsl";
        const auto materialHeader = ISFScanner::materialHeader(material);
        if (!materialHeader) qFatal("Material header could not be parsed");
        QTemporaryDir materialFixture;
        QFile materialVertex(materialFixture.filePath("Material.vs"));
        const QByteArray materialVertexCode = R"(
            flat out mat3 materialTransform;
            void materialVsFunc(vec2 uv) { materialTransform = mat3(phase); }
        )";
        if (!materialFixture.isValid() || !materialVertex.open(QIODevice::WriteOnly) ||
            materialVertex.write(materialVertexCode) != materialVertexCode.size())
            qFatal("Could not write the Material vertex fixture");
        materialVertex.close();
        preview.load(material, *materialHeader, materialFixture.filePath("Material.fs"));
        preview.seek(0.5);
        const auto materialImage = preview.grabFramebuffer();
        if (!compiled || materialImage.isNull())
            qFatal("Material preview failed: %s", qPrintable(status));
        const auto materialPixel = materialImage.pixelColor(materialImage.width() / 2, materialImage.height() / 2);
        if (qAbs(materialPixel.red() - 64) > 2 || qAbs(materialPixel.blue() - 64) > 2)
            qFatal("Material animator or time_base did not follow the preview clock");

        const QByteArray transition = R"(/*{"INPUTS":[
            {"NAME":"startImage","TYPE":"image"},{"NAME":"endImage","TYPE":"image"},
            {"NAME":"progress","TYPE":"float","DEFAULT":0}]}*/
            void main() {
                gl_FragColor = mix(IMG_NORM_THIS_PIXEL(startImage), IMG_NORM_THIS_PIXEL(endImage), progress);
            })";
        const QByteArray red = R"(/*{}*/ void main() { gl_FragColor = vec4(1, 0, 0, 1); })";
        const QByteArray blue = R"(/*{}*/ void main() { gl_FragColor = vec4(0, 0, 1, 1); })";
        preview.load(transition, *ISFScanner::header(transition), {});
        preview.setShaderInput("startImage", red, *ISFScanner::header(red), {});
        preview.setShaderInput("endImage", blue, *ISFScanner::header(blue), {});
        preview.setTransitionAnimation(true);
        const int blueBySecond[] = {0, 0, 128, 255, 255, 128, 0};
        for (int second = 0; second <= 6; ++second) {
            preview.seek(second);
            const auto frame = preview.grabFramebuffer();
            if (frame.isNull()) qFatal("Missing transition frame");
            const auto pixel = frame.pixelColor(frame.width() / 2, frame.height() / 2);
            const int expectedBlue = blueBySecond[second];
            if (qAbs(pixel.blue() - expectedBlue) > 2 || qAbs(pixel.red() - (255 - expectedBlue)) > 2)
                qFatal("Incorrect transition frame at second %d", second);
        }
        const QByteArray multipass = R"(/*{"PASSES":[{"TARGET":"first","PERSISTENT":true},{}]}*/
            void main() {
                if (PASSINDEX == 0) gl_FragColor = vec4(0.8, 0.2, 0.4, 1.0);
                else gl_FragColor = IMG_NORM_THIS_PIXEL(first);
            })";
        preview.load(multipass, *ISFScanner::header(multipass), {});
        const auto image = preview.grabFramebuffer();
        if (!compiled || image.isNull()) qFatal("Multipass failed: %s", qPrintable(status));
        const auto pixel = image.pixelColor(image.width() / 2, image.height() / 2);
        if (qAbs(pixel.red() - 204) > 2 || qAbs(pixel.green() - 51) > 2 || qAbs(pixel.blue() - 102) > 2)
            qFatal("Multipass preview did not sample the previous pass");
        // What other ISF hosts play: a last pass with a target, a target drawn twice, one named as an image input,
        // a pass without a target before the last
        const struct { const char *what, *shader; } shapes[] = {
            {"A last pass with a target", R"(/*{"PASSES":[{"TARGET":"small","WIDTH":8,"HEIGHT":8}]}*/
                void main() { gl_FragColor = vec4(0.8, 0.2, 0.4, 1.0); })"},
            {"A target drawn twice", R"(/*{"PASSES":[{"TARGET":"twice"},{"TARGET":"twice"},{}]}*/
                void main() {
                    if (PASSINDEX == 0) gl_FragColor = vec4(0.4, 0.1, 0.2, 1.0);
                    else if (PASSINDEX == 1) gl_FragColor = vec4(IMG_NORM_THIS_PIXEL(twice).rgb * 2.0, 1.0);
                    else gl_FragColor = IMG_NORM_THIS_PIXEL(twice);
                })"},
            {"A target named as an image input",
             R"(/*{"INPUTS":[{"NAME":"both","TYPE":"image"}],"PASSES":[{"TARGET":"both"},{}]}*/
                void main() {
                    if (PASSINDEX == 0) gl_FragColor = vec4(0.8, 0.2, 0.4, 1.0);
                    else gl_FragColor = IMG_NORM_THIS_PIXEL(both);
                })"},
            {"A pass without a target before the last", R"(/*{"PASSES":[{},{"TARGET":"first"},{}]}*/
                void main() {
                    if (PASSINDEX == 0) gl_FragColor = vec4(0.0, 1.0, 0.0, 1.0);
                    else if (PASSINDEX == 1) gl_FragColor = vec4(0.8, 0.2, 0.4, 1.0);
                    else gl_FragColor = IMG_NORM_THIS_PIXEL(first);
                })"},
        };
        for (const auto &[what, shader] : shapes) {
            preview.load(shader, *ISFScanner::header(shader), {});
            const auto drawn = preview.grabFramebuffer();
            if (!compiled || drawn.isNull()) qFatal("%s: %s", what, qPrintable(status));
            const auto centre = drawn.pixelColor(drawn.width() / 2, drawn.height() / 2);
            if (qAbs(centre.red() - 204) > 2 || qAbs(centre.green() - 51) > 2 || qAbs(centre.blue() - 102) > 2)
                qFatal("%s drew the wrong picture", what);
        }
        // ISF 1's persistent buffers keep their picture from one frame to the next
        const QByteArray kept = R"(/*{"PERSISTENT_BUFFERS":["kept"],"PASSES":[{"TARGET":"kept"},{}]}*/
            void main() {
                if (PASSINDEX == 0) gl_FragColor = vec4(FRAMEINDEX == 0 ? 0.8 : IMG_NORM_THIS_PIXEL(kept).r, 0.0, 0.0, 1.0);
                else gl_FragColor = IMG_NORM_THIS_PIXEL(kept);
            })";
        preview.load(kept, *ISFScanner::header(kept), {});
        preview.setPlaying(true);
        QImage later;
        for (int i = 0; i < 4; ++i) later = preview.grabFramebuffer();
        preview.setPlaying(false);
        if (qAbs(later.pixelColor(later.width() / 2, later.height() / 2).red() - 204) > 2)
            qFatal("PERSISTENT_BUFFERS did not keep a buffer");
        preview.setFixedRenderSize(QSize(80, 160));
        const QByteArray resolution = R"(/*{}*/
            void main() { gl_FragColor = vec4(RENDERSIZE / 255.0, 0.25, 1.0); })";
        preview.load(resolution, *ISFScanner::header(resolution), {});
        for (const QSize widgetSize : {QSize(320, 180), QSize(420, 240)}) {
            preview.resize(widgetSize);
            const auto fixed = preview.grabFramebuffer();
            const auto center = fixed.pixelColor(fixed.width() / 2, fixed.height() / 2);
            const auto margin = fixed.pixelColor(1, fixed.height() / 2);
            if (qAbs(center.red() - 80) > 2 || qAbs(center.green() - 160) > 2 || margin == center)
                qFatal("Fixed preview did not preserve the shader resolution and aspect ratio");
        }
        QTemporaryDir fixture;
        if (!fixture.isValid()) qFatal("Could not create vertex fixture directory");
        QFile vertex(fixture.filePath("Shader.vs"));
        const QByteArray vertexCode = R"(
            varying float fromVertex;
            void main() { isf_vertShaderInit(); fromVertex = gain; })";
        if (!vertex.open(QIODevice::WriteOnly) || vertex.write(vertexCode) != vertexCode.size())
            qFatal("Could not write vertex fixture");
        vertex.close();
        const QByteArray custom = R"glsl(/*{
            "INPUTS":[{"NAME":"gain","TYPE":"float","DEFAULT":0.75}],
            "PASSES":[{"TARGET":"small","WIDTH":"floor($WIDTH * $gain)","HEIGHT":8,"FLOAT":true},{}]
        }*/
            varying float fromVertex;
            void main() {
                if (PASSINDEX == 0)
                    gl_FragColor = vec4(RENDERSIZE.x / 255.0, 2.0, fromVertex, 1.0);
                else {
                    vec4 sampleValue = IMG_NORM_THIS_PIXEL(small);
                    gl_FragColor = vec4(sampleValue.r, sampleValue.g * 0.25, sampleValue.b, 1.0);
                }
            })glsl";
        preview.load(custom, *ISFScanner::header(custom), fixture.filePath("Shader.fs"));
        const auto customImage = preview.grabFramebuffer();
        if (!compiled || customImage.isNull()) qFatal("Custom shader: %s", qPrintable(status));
        const auto customPixel = customImage.pixelColor(customImage.width() / 2, customImage.height() / 2);
        if (qAbs(customPixel.red() - 60) > 2 || qAbs(customPixel.green() - 128) > 2 ||
            qAbs(customPixel.blue() - 191) > 2)
            qFatal("Companion vertex, default input, or sized float pass produced the wrong pixel");

        const QByteArray oversized = R"(/*{"PASSES":[{"TARGET":"large","FLOAT":true},{}]}*/
            void main() { gl_FragColor = vec4(1.0); })";
        preview.setFixedRenderSize(QSize(4096, 4096));
        preview.load(oversized, *ISFScanner::header(oversized), {});
        preview.grabFramebuffer();
        if (!status.contains("256 MiB") && !status.contains("texture limit"))
            qFatal("Oversized buffers were not rejected: %s", qPrintable(status));
        preview.setFixedRenderSize(QSize(80, 160));
        preview.grabFramebuffer();
        if (!compiled) qFatal("Preview did not recover after reducing the size");

        // Video outputs: nothing is read back until one is enabled; the picture they get is the one rendered, upright
        const QByteArray halves = R"(/*{}*/
            void main() { gl_FragColor = isf_FragNormCoord.y > 0.5 ? vec4(1, 0, 0, 1) : vec4(0, 0, 1, 1); })";
        preview.setFixedRenderSize(QSize());
        preview.resize(320, 180);
        preview.load(halves, *ISFScanner::header(halves), {});
        std::mutex tapLock;
        std::vector<CpuFrame> taps;
        preview.grabFramebuffer();
        preview.engineOutputs().setTestOutput(std::shared_ptr<CpuOutput>(createTapOutput([&](const CpuFrame &frame) {
            std::lock_guard guard(tapLock);
            taps.push_back(frame);
        })));
        for (int i = 0; i < 6; ++i) {
            const auto frame = preview.grabFramebuffer(); // the screen keeps showing the picture, upright
            const auto top = frame.pixelColor(frame.width() / 2, 2), bottom = frame.pixelColor(frame.width() / 2, frame.height() - 3);
            if (top.red() < 250 || top.blue() > 5 || bottom.blue() < 250 || bottom.red() > 5)
                qFatal("The preview changed while an output was enabled ");
            QThread::msleep(20);
        }
        QThread::msleep(200);
        {
            std::lock_guard guard(tapLock);
            if (taps.empty()) qFatal("An enabled output received no picture");
            const auto &frame = taps.back();
            const auto stride = size_t(frame.width) * 4;
            if (frame.rgba.size() != stride * size_t(frame.height) || frame.width < 100)
                qFatal("The output's picture has the wrong size");
            const uint8_t *bottomRow = frame.rgba.data() + stride * 2, *topRow = frame.rgba.data() + stride * size_t(frame.height - 3);
            // The textures' order: the bottom row first
            if (bottomRow[2] < 250 || bottomRow[0] > 5 || topRow[0] < 250 || topRow[2] > 5)
                qFatal("The output's picture is not the rendered one (orientation or channels)");
        }
        preview.engineOutputs().setTestOutput(nullptr);
        const auto after = preview.grabFramebuffer();
        if (after.pixelColor(after.width() / 2, 2).red() < 250) qFatal("The preview broke after the output stopped");
        // The batch checker reports the same results as the preview, while the preview keeps working.
        ShaderChecker checker;
        if (const auto error = checker.initialize(); !error.isEmpty()) qFatal("Checker: %s", qPrintable(error));
        const QByteArray valid = R"(/*{"INPUTS":[{"NAME":"inputImage","TYPE":"image"}]}*/
            void main() { gl_FragColor = IMG_THIS_NORM_PIXEL(inputImage); })";
        const QByteArray broken = R"(/*{"INPUTS":[]}*/
            void main() { gl_FragColor = vec4(undeclaredValue); })";
        if (const auto error = checker.check(valid, *ISFScanner::header(valid), {}); !error.isEmpty())
            qFatal("A valid shader failed the check: %s", qPrintable(error));
        if (!checker.check(broken, *ISFScanner::header(broken), {}).contains("undeclaredValue"))
            qFatal("A compiler error was not reported by the check");
        preview.grabFramebuffer();
        if (!compiled) qFatal("The preview stopped rendering after a batch check");
        app.quit();
    });
    return app.exec();
}
