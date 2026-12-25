#include "ShaderEngine.h"
#include "ISFScanner.h"
#include "DimensionExpression.h"
#include "MaterialSource.h"
#include "TestPatterns.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <QRegularExpression>
#include <QVector3D>

static void initializeMaterialResources() {
    Q_INIT_RESOURCE(madmapper);
}


struct ShaderEngine::ShaderInput {
    ShaderEngine engine;
    QString status;
    bool initialized = false;
    bool usable = false;

    ~ShaderInput() {
        if (initialized) engine.release();
    }
};

// The compiled shaders and where their uniform block holds each value.
struct ShaderEngine::Program {
    QShader vertex, fragment;
    QHash<QString, int> offsets;
    QStringList samplers; // in binding order: binding 1, 2…
    int blockSize = 0;
};

namespace {
const QColor background = QColor::fromRgbF(0.08f, 0.09f, 0.11f);
const QSize shaderInputSize(640, 360);

QImage glImage(const QImage &image) { // bottom row first, as textures hold their pictures
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    return image.convertToFormat(QImage::Format_RGBA8888).flipped(Qt::Vertical);
#else
    return image.convertToFormat(QImage::Format_RGBA8888).mirrored();
#endif
}

std::unique_ptr<QRhiTexture> newTexture(QRhi *rhi, QRhiTexture::Format format, const QSize &size) {
    std::unique_ptr<QRhiTexture> texture(rhi->newTexture(format, size));
    if (!texture->create()) return nullptr;
    return texture;
}

// The varyings a body declares (varying, in or out at the start of a line) at explicit locations, which SPIR-V
// requires: the same name, the same location in both stages. Location 0 is isf_FragNormCoord's.
QString locateVaryings(const QString &body, bool vertex, QHash<QString, int> &locations, int &next) {
    static const QRegularExpression declaration(QStringLiteral(
        R"(^([ \t]*)((?:(?:flat|smooth|noperspective|centroid)[ \t]+)*)(varying|in|out)[ \t]+((?:(?:flat|smooth|noperspective|centroid|highp|mediump|lowp)[ \t]+)*)(\w+)[ \t]+(\w+(?:\s*\[[^\]]*\])?(?:\s*,\s*\w+(?:\s*\[[^\]]*\])?)*)\s*;)"),
        QRegularExpression::MultilineOption);
    static const QRegularExpression declarator(QStringLiteral(R"((\w+)(?:\s*\[\s*(\d*)[^\]]*\])?)"));
    QString result;
    qsizetype last = 0;
    for (auto it = declaration.globalMatch(body); it.hasNext();) {
        const auto match = it.next();
        const auto qualifier = match.captured(3);
        if ((vertex && qualifier == "in") || (!vertex && qualifier == "out")) continue; // an attribute, an output
        const auto type = match.captured(5);
        const int columns = type.startsWith("mat") && type.size() > 3 ? type.at(3).digitValue() : 1;
        QString lines;
        for (auto names = declarator.globalMatch(match.captured(6)); names.hasNext();) {
            const auto one = names.next();
            const auto name = one.captured(1);
            if (!locations.contains(name)) {
                locations.insert(name, next);
                next += qMax(1, columns) * qMax(1, one.captured(2).toInt());
            }
            lines += QStringLiteral("layout(location = %1) %3%2 %4 %5; ").arg(locations.value(name))
                         .arg(vertex ? "out" : "in", match.captured(2) + match.captured(4), type, one.captured(0));
        }
        result += body.mid(last, match.capturedStart() - last) + match.captured(1) + lines;
        // the line numbers of the compiler's messages stay those of the file
        result += QString(match.captured(0).count('\n'), '\n');
        last = match.capturedEnd();
    }
    return result + body.mid(last);
}

// Names that are free in OpenGL's GLSL but reserved by Vulkan's GLSL or by Metal, and built-ins a shader defines
// again (float round(float x)), which Vulkan's compiler refuses.
QString renames(const QString &body) {
    QString result;
    for (const char *name : {"signed", "sample", "sampler", "buffer", "shared", "precise", "patch"})
        result += QStringLiteral("#define %1 isf_%1\n").arg(QLatin1String(name));
    static const QRegularExpression redefined(QStringLiteral(
        R"(\b(?:float|vec[234]|int)\s+(round|trunc|roundEven|fract|sign|mod|mix|clamp|step|smoothstep|saturate)\s*\()"));
    QStringList names;
    for (auto it = redefined.globalMatch(body); it.hasNext();) {
        const auto name = it.next().captured(1);
        if (!names.contains(name)) names << name;
    }
    for (const auto &name : names) result += QStringLiteral("#define %1 isf_%1\n").arg(name);
    return result;
}
}

void ShaderEngine::reportCompiled() { emit status(QStringLiteral("Preview compiled"), true); }
void ShaderEngine::reportError(const QString &message) { emit status(message, false); }

ShaderEngine::ShaderEngine() { clock.start(); materialClock.start(); }
ShaderEngine::~ShaderEngine() = default;

void ShaderEngine::release() {
    outputManager.release(); // waits for the read-backs in flight, which use the picture
    shaderInputs.clear();
    liveInput.reset();
    textures.clear();
    renderPasses.clear();
    passBuffers.clear();
    screenBlit.release();
    inputBlit.release();
    bufferBlit.release();
    unfiltered.reset();
    output.reset();
    program.reset();
    vertices.reset();
    clampSampler.reset();
    repeatSampler.reset();
    rhi = nullptr;
}

void ShaderEngine::load(const QByteArray &code, const QJsonObject &metadata, const QString &file) {
    emit glslDiagnostic({}, {}, {}, 0);
    const bool nextFx = !code.isEmpty() && ISFScanner::classify(metadata) == ISFType::FX;
    if (path != file || !nextFx) {
        liveInput.reset();
        lastVideo = {};
    }
    source = code;
    header = metadata;
    path = file;
    values.clear();
    eventCounts.clear();
    materialChoices.clear();
    materialDefines.clear();
    const bool material = ISFScanner::isMadMapperMaterial(code);
    for (const auto &entry : header.value("INPUTS").toArray()) {
        const auto input = entry.toObject();
        const auto name = input.value("NAME").toString();
        if (name.isEmpty()) continue;
        const auto type = input.value("TYPE").toString();
        const auto value = input.value("DEFAULT");
        if (material) {
            if (type == "long") materialChoices.insert(name, input.value("LABELS").toArray());
            if ((type == "long" || type == "bool") &&
                input.value("FLAGS").toString().split(',').contains("generate_as_define"))
                materialDefines.insert(name);
        }
        if (type == "float") values.insert(name, value.toDouble(input.value("MIN").toDouble()));
        else if (type == "long") {
            const auto choices = input.value("VALUES").toArray();
            int initial = value.toInt(choices.isEmpty() ? input.value("MIN").toInt() : choices.first().toInt());
            if (!choices.isEmpty() && !choices.contains(QJsonValue(initial))) initial = choices.first().toInt();
            values.insert(name, initial);
        } else if (type == "bool") values.insert(name, value.toBool(value.toInt() != 0));
        else if (type == "event") {
            values.insert(name, false);
            eventCounts.insert(name, 0);
        }
        else if (type == "floatRange") {
            const auto endpoints = value.toArray();
            const double minimum = input.value("MIN").toDouble(qMin(0., endpoints.at(0).toDouble()));
            const double fallbackMax = std::max({1., endpoints.at(0).toDouble(), endpoints.at(1).toDouble()});
            const double maximum = qMax(minimum, input.value("MAX").toDouble(fallbackMax));
            const double lower = qBound(minimum, endpoints.at(0).toDouble(minimum), maximum);
            const double upper = qBound(lower, endpoints.at(1).toDouble(maximum), maximum);
            values.insert(name, QVariant::fromValue(QVector2D(lower, upper)));
        }
        else if (type == "point2D" || type == "point3D" || type == "color") {
            const auto components = value.toArray();
            const auto coordinate = [&](int index) {
                const double fallback = type == "color" ? 1.0 : 0.0;
                return components.size() > index ? components.at(index).toDouble(fallback) : fallback;
            };
            if (type == "point2D") values.insert(name, QVariant::fromValue(QVector2D(coordinate(0), coordinate(1))));
            else if (type == "point3D")
                values.insert(name, QVariant::fromValue(QVector3D(coordinate(0), coordinate(1), coordinate(2))));
            else values.insert(name, QVariant::fromValue(QVector4D(qBound(0., coordinate(0), 1.),
                qBound(0., coordinate(1), 1.), qBound(0., coordinate(2), 1.), qBound(0., coordinate(3), 1.))));
        }
    }
    images.clear();
    shaderInputs.clear();
    lastInputStatus.clear();
    fxInput = nextFx;
    filterEnabled = true;
    transitionAnimated = false;
    transitionOffset = 0.0;
    videoFrame = {};
    videoClock.invalidate();
    dirty = imagesDirty = true;
    seek(0);
}

QSize ShaderEngine::renderSize(const QSize &viewportSize) const {
    return fixedRenderSize.isEmpty() ? viewportSize : fixedRenderSize;
}

void ShaderEngine::setFixedRenderSize(const QSize &size) {
    if (fixedRenderSize == size) return;
    fixedRenderSize = size;
    resetHistory = true;
    if (fixedOutputError && program) reportCompiled();
    fixedOutputError = false;
}

void ShaderEngine::setPlaying(bool value) { playing = value; clock.restart(); }
void ShaderEngine::setFilterEnabled(bool enabled) {
    filterEnabled = enabled;
    videoClock.invalidate();
    clock.restart();
    resetHistory = true;
}

void ShaderEngine::seek(double value) {
    resetHistory = true;
    generators.reset();
    videoClock.invalidate();
    time = value;
    frame = 0;
    clock.restart();
    for (auto &entry : shaderInputs) entry.second->engine.seek(value);
    emit timeChanged(time);
}
void ShaderEngine::setValue(const QString &name, const QVariant &value) {
    if (materialDefines.contains(name) && values.value(name) != value) dirty = true;
    if (auto event = eventCounts.find(name); event != eventCounts.end() && value.toBool()) ++event.value();
    values[name] = value;
}
QVariant ShaderEngine::value(const QString &name) const {
    if (transitionAnimated && name == "progress") {
        const double elapsed = time + transitionOffset;
        const double phase = elapsed - 6.0 * std::floor(elapsed / 6.0);
        return qBound(0.0, qMin((phase - 1.0) / 2.0, (6.0 - phase) / 2.0), 1.0);
    }
    return values.value(name);
}

void ShaderEngine::setTransitionAnimation(bool enabled) {
    if (transitionAnimated == enabled) return;
    if (enabled) {
        const double progress = qBound(0.0, values.value("progress").toDouble(), 1.0);
        transitionOffset = (progress > 0.0 ? 1.0 + 2.0 * progress : 0.0) - time;
    } else {
        values.insert("progress", value("progress"));
    }
    transitionAnimated = enabled;
}

void ShaderEngine::setLiveInput(std::unique_ptr<LiveInput> input) {
    shaderInputs.erase("inputImage");
    imagesDirty = true;
    liveInput = std::move(input);
    images.remove("inputImage");
    lastVideo = {};
    lastInputStatus.clear();
    videoClock.invalidate();
}

void ShaderEngine::useTestCard() { setLiveInput(nullptr); }

void ShaderEngine::setShaderInput(const QString &name, const QByteArray &code,
                                  const QJsonObject &metadata, const QString &file) {
    if (code.isEmpty() || ISFScanner::classify(metadata) != ISFType::Generator) return;
    if (name == "inputImage" && fxInput) setLiveInput(nullptr);
    images.remove(name);
    imagesDirty = true;
    auto input = std::make_unique<ShaderInput>();
    auto *state = input.get();
    connect(&state->engine, &ShaderEngine::status, &state->engine,
            [state](const QString &message) { state->status = message; });
    state->engine.load(code, metadata, file);
    shaderInputs[name] = std::move(input);
}

bool ShaderEngine::needsAudio() const {
    for (const auto &entry : header.value("INPUTS").toArray()) {
        const auto type = entry.toObject().value("TYPE").toString();
        if (type == "audio" || type == "audioFFT") return true;
    }
    return std::any_of(shaderInputs.begin(), shaderInputs.end(),
        [](const auto &entry) { return entry.second->engine.needsAudio(); });
}

void ShaderEngine::setAudioFrame(std::shared_ptr<const AudioFrame> frame) {
    audioFrame = std::move(frame);
}

void ShaderEngine::renderShaderInputs(QRhiCommandBuffer *cb) {
    for (auto &[name, input] : shaderInputs) {
        if (!input->initialized) {
            input->engine.initialize(rhi);
            input->initialized = true;
        }
        if (input->engine.isPlaying() != playing) input->engine.setPlaying(playing);
        input->engine.setAudioFrame(audioFrame);
        input->engine.render(cb, shaderInputSize);
        const bool usable = input->engine.program && input->engine.picture() && input->engine.bufferError.isEmpty();
        if (!usable && !input->status.isEmpty())
            emit shaderInputError(name, std::exchange(input->status, QString{}));
        if (usable != input->usable && fxInput && name == "inputImage") {
            lastInputStatus.clear();
            videoClock.invalidate();
            emit testCardActiveChanged(!usable);
        }
        input->usable = usable;
    }
}

void ShaderEngine::setImage(const QString &name, const QImage &image) {
    shaderInputs.erase(name);
    if (name == "inputImage" && fxInput) {
        setLiveInput(nullptr);
        emit testCardActiveChanged(image.isNull());
    }
    if (image.isNull()) images.remove(name);
    else images[name] = image;
    imagesDirty = true;
}

void ShaderEngine::updateVideoInput(QRhiResourceUpdateBatch *updates) {
    const auto shader = shaderInputs.find("inputImage");
    if (shader != shaderInputs.end() && shader->second->usable) return;
    const bool refresh = !videoClock.isValid();
    if (!fxInput || images.contains("inputImage") || (!refresh && (!playing || videoClock.elapsed() < 33))) return;
    videoClock.start();
    QImage pixels;
    QString status;
    if (liveInput) {
        pixels = liveInput->frame();
        if (!pixels.isNull()) lastVideo = pixels;
        const auto error = liveInput->error();
        if (!error.isEmpty()) {
            status = error + " Showing the test card.";
            lastVideo = {};
        } else if (lastVideo.isNull()) {
            status = "Waiting for a live frame…";
        } else {
            status = "Live input received.";
            if (pixels.isNull()) {
                if (!refresh && status == lastInputStatus) return;
                pixels = lastVideo;
            }
        }
    } else {
        status = "Animated test card";
    }
    if (status != lastInputStatus) {
        lastInputStatus = status;
        emit inputStatus(status);
        emit testCardActiveChanged(pixels.isNull());
    }
    if (pixels.isNull()) pixels = TestPatterns::testCard(time);
    videoFrame = pixels;
    if (!filterEnabled) return;
    pixels = glImage(pixels);
    for (auto &entry : textures) {
        if (entry.name != "inputImage") continue;
        if (!entry.texture || entry.texture->pixelSize() != pixels.size()) {
            if (entry.texture) entry.texture.release()->deleteLater(); // the batch may still upload to it
            entry.texture = newTexture(rhi, QRhiTexture::RGBA8, pixels.size());
        }
        if (entry.texture) updates->uploadTexture(entry.texture.get(), pixels);
        break;
    }
}

void ShaderEngine::initialize(QRhi *device) {
    rhi = device;
    vertices.reset(rhi->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, 6 * sizeof(float)));
    clampSampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                       QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
    repeatSampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                        QRhiSampler::Repeat, QRhiSampler::Repeat));
    if (!vertices->create() || !clampSampler->create() || !repeatSampler->create())
        qWarning("ISFLab: could not create the renderer's resources.");
    verticesUploaded = false;
    dirty = imagesDirty = true;
    fixedOutputError = false;
    videoClock.invalidate();
}

void ShaderEngine::compile(QRhiResourceUpdateBatch *) {
    dirty = false;
    program.reset();
    bufferError.clear();
    textures.clear();
    types.clear();
    audioTextures.clear();
    if (source.isEmpty()) return;
    renderPasses.clear();
    passBuffers.clear();
    resetHistory = true;
    const bool material = ISFScanner::isMadMapperMaterial(source);
    static const bool resourcesReady = [] { initializeMaterialResources(); return true; }();
    Q_UNUSED(resourcesReady);
    generators.clear();
    auto passes = header.value("PASSES").toArray();
    if (passes.isEmpty()) passes.append(QJsonObject{});
    if (passes.size() > 16) {
        reportError("Preview supports up to 16 passes.");
        return;
    }
    QByteArray frag = R"(
#define IMG_NORM_PIXEL(img, p) texture2D(img, p)
#define IMG_NORM_THIS_PIXEL(img) texture2D(img, isf_FragNormCoord)
#define IMG_THIS_NORM_PIXEL(img) texture2D(img, isf_FragNormCoord)
#define vv_FragNormCoord isf_FragNormCoord
)";
    if (material)
        frag += "#define IMG_NORM_PIXEL_LOD(img, uv, lod) textureLod(img, uv, lod)\n"
                "#define IMG_TEXEL_FETCH(img, uv, lod) texelFetch(img, uv, int(lod))\n";
    // The uniforms, in one std140 block, and each image at a binding of its own
    auto candidate = std::make_unique<Program>();
    QByteArray block = "layout(std140, binding = 0) uniform IsfUniforms {\n";
    QByteArray samplers;
    const auto member = [&](const QByteArray &type, const QString &name) {
        const int size = type == "vec4" ? 16 : type == "vec3" ? 12 : type == "vec2" ? 8 : 4;
        const int align = size == 12 ? 16 : size;
        const int offset = (candidate->blockSize + align - 1) / align * align;
        candidate->offsets.insert(name, offset);
        candidate->blockSize = offset + size;
        block += "    " + type + " " + name.toUtf8() + ";\n";
    };
    member("vec2", "RENDERSIZE");
    member("float", "TIME");
    member("float", "TIMEDELTA");
    member("vec4", "DATE");
    member("int", "FRAMEINDEX");
    member("int", "PASSINDEX");
    member("float", "isf_ndcFlip");
    if (material) member("float", "CLOCK_TIME");
    const QHash<QString, QString> glTypes = {
        {"float","float"}, {"bool","bool"}, {"event","bool"}, {"long","int"},
        {"point2D","vec2"}, {"floatRange","vec2"}, {"point3D","vec3"}, {"color","vec4"}, {"image","sampler2D"}, {"audio","sampler2D"}, {"audioFFT","sampler2D"}
    };
    const QRegularExpression identifier("^[a-zA-Z_][a-zA-Z_0-9]*$");
    const auto add = [&](const QString &name, const QString &type) {
        if (!identifier.match(name).hasMatch() || !glTypes.contains(type) || types.contains(name)) return;
        types[name] = glTypes.value(type);
        if (types.value(name) != "sampler2D") {
            member(types.value(name).toUtf8(), name);
            return;
        }
        candidate->samplers << name;
        samplers += "layout(binding = " + QByteArray::number(candidate->samplers.size()) + ") uniform sampler2D " +
                    name.toUtf8() + ";\n";
        member("vec2", "_isflab_size_" + name);
    };
    for (const auto &entry : header.value("INPUTS").toArray()) {
        const auto obj = entry.toObject();
        const auto name = obj.value("NAME").toString();
        const auto type = obj.value("TYPE").toString();
        add(name, type);
        if (type == "audio" || type == "audioFFT") {
            const int width = obj.value("MAX").toInt(material ? obj.value("SIZE").toInt() : 0);
            audioTextures.insert(name, {type == "audioFFT", qMax(0, width)});
        }
        if (materialDefines.contains(name)) {
            const auto selected = values.value(name);
            const auto choices = materialChoices.value(name);
            const auto options = obj.value("VALUES").toArray();
            const auto option = std::find(options.begin(), options.end(), QJsonValue(selected.toInt()));
            const auto index = option - options.begin();
            QString label = type == "bool" ? (selected.toBool() ? "true" : "false")
                : option != options.end() && index < choices.size() ? choices.at(index).toString() : selected.toString();
            label.replace(QRegularExpression("[^a-zA-Z_0-9]"), "_");
            const auto define = name + "_IS_" + label;
            if (identifier.match(define).hasMatch()) frag += "#define " + define.toUtf8() + " 1\n";
        }
    }
    if (material) {
        for (const auto &entry : header.value("GENERATORS").toArray()) {
            const auto generator = entry.toObject();
            const auto name = generator.value("NAME").toString();
            const auto type = generator.value("TYPE").toString();
            if (!MaterialGenerators::isSupportedType(type) || !identifier.match(name).hasMatch() || types.contains(name)) {
                reportError(QString("Unsupported Material generator: %1 (%2)").arg(name, type));
                return;
            }
            add(name, "float");
            generators.add(name, type, generator.value("PARAMS").toObject());
        }
    }
    if (const auto cycle = generators.order(); !cycle.isEmpty()) {
        reportError("Circular Material generator dependency: " + cycle);
        return;
    }
    QStringList missingImages;
    const auto imported = header.value("IMPORTED").toObject();
    for (auto it = imported.begin(); it != imported.end(); ++it) {
        const auto relative = it.value().toObject().value("PATH").toString();
        QImage image;
        if (!relative.isEmpty() && QDir::isRelativePath(relative))
            image.load(QFileInfo(path).dir().filePath(relative));
        if (material && image.isNull() && QFileInfo(relative).fileName() == "noiseLUT.png")
            image.load(materialResourceRoot + "noiseLUT.png");
        if (image.isNull()) {
            if (!material) {
                reportError("Missing imported image: " + relative);
                return;
            }
            missingImages << QString("%1 (%2)").arg(relative, it.key());
            image = QImage(256, 2, QImage::Format_RGBA8888);
            const bool lut = QFileInfo(relative).completeBaseName().contains("lut", Qt::CaseInsensitive);
            for (int x = 0; x < image.width(); ++x)
                for (int y = 0; y < image.height(); ++y)
                    image.setPixelColor(x, y, lut ? QColor(x, x, x) : QColor(128, 128, 128));
        }
        add(it.key(), "image");
        images[it.key()] = image;
    }
    // ISF 1 names the persistent buffers apart: a list, or an object by name
    QStringList persistentBuffers;
    const auto persistent = header.value("PERSISTENT_BUFFERS");
    for (const auto &name : persistent.toArray()) persistentBuffers << name.toString();
    persistentBuffers << persistent.toObject().keys();
    for (int i = 0; i < passes.size(); ++i) {
        const auto pass = passes[i].toObject();
        const auto target = pass.value("TARGET").toString();
        const auto flag = [&](const char *key) {
            const auto value = pass.value(key);
            return value.toBool() || value.toDouble() > 0;
        };
        auto &added = renderPasses.emplace_back();
        if (target.isEmpty()) continue;
        auto buffer = std::find_if(passBuffers.begin(), passBuffers.end(),
                                   [&](const PassBuffer &known) { return known.name == target; });
        if (buffer == passBuffers.end()) {
            // An image input of the same name is the pass's picture; any other input cannot be
            const bool imageInput = types.value(target) == "sampler2D" && !audioTextures.contains(target);
            if (!identifier.match(target).hasMatch() || (types.contains(target) && !imageInput)) {
                reportError("Invalid pass target: " + target);
                return;
            }
            add(target, "image");
            PassBuffer created;
            created.name = target;
            created.width = pass.value("WIDTH");
            created.height = pass.value("HEIGHT");
            passBuffers.push_back(std::move(created));
            buffer = std::prev(passBuffers.end());
        }
        buffer->persistent |= flag("PERSISTENT") || persistentBuffers.contains(target);
        buffer->floatingPoint |= flag("FLOAT");
        ++buffer->draws;
        added.buffer = int(buffer - passBuffers.begin());
    }
    if (candidate->samplers.size() > 16) {
        reportError("Too many textures for this GPU.");
        return;
    }
    const auto start = ISFScanner::headerStart(source);
    const auto end = start < 0 ? -1 : source.indexOf("*/", start + 2);
    if (end < 0) {
        reportError("Invalid ISF JSON header.");
        return;
    }
    const auto body = source.mid(end + 2);
    // Specialize the pixel helpers for each named ISF texture.
    QList<QPair<QRegularExpression, QString>> imageReplacements;
    QByteArray helpers;
    for (const auto &name : std::as_const(candidate->samplers)) {
        const auto size = "_isflab_size_" + name;
        const auto pixel = "_isflab_pixel_" + name;
        helpers += "vec4 " + pixel.toUtf8() + "(vec2 p) { return texture(" + name.toUtf8() +
                   ", p / " + size.toUtf8() + "); }\n";
        imageReplacements.emplaceBack(QRegularExpression("\\bIMG_SIZE\\s*\\(\\s*" + name + "\\s*\\)"), size);
        imageReplacements.emplaceBack(QRegularExpression("\\bIMG_THIS_PIXEL\\s*\\(\\s*" + name + "\\s*\\)"), "texture2D(" + name + ", isf_FragNormCoord)");
        imageReplacements.emplaceBack(QRegularExpression("\\bIMG_PIXEL\\s*\\(\\s*" + name + "\\s*,"), pixel + "(");
    }
    // A uniform the shader declares again (OpenGL accepts it) is already in the block
    static const QRegularExpression redeclared(
        R"(^[ \t]*uniform[ \t]+(?:(?:highp|mediump|lowp)[ \t]+)?\w+[ \t]+(\w+)[ \t]*;)",
        QRegularExpression::MultilineOption);
    const auto adapt = [&](QString shader) {
        for (const auto &[pattern, replacement] : imageReplacements)
            shader.replace(pattern, replacement);
        for (qsizetype from = 0;;) {
            const auto match = redeclared.match(shader, from);
            if (!match.hasMatch()) break;
            if (candidate->offsets.contains(match.captured(1)) || types.contains(match.captured(1)))
                shader.remove(match.capturedStart(), match.capturedLength());
            else from = match.capturedEnd();
        }
        return shader;
    };
    const auto vertexPath = ISFScanner::companionVertexPath(path);
    QStringList includeFiles{path};
    QStringList vertexIncludes{vertexPath};
    QString vertexBody;
    if (!vertexPath.isEmpty()) {
        QFile vertexFile(vertexPath);
        if (!vertexFile.open(QIODevice::ReadOnly)) {
            reportError("Cannot read vertex shader: " + vertexPath);
            return;
        }
        auto vertexSource = vertexFile.readAll();
        if (vertexFile.error() != QFile::NoError) {
            reportError("Cannot read vertex shader: " + vertexPath);
            return;
        }
        if (vertexSource.startsWith("\xef\xbb\xbf")) vertexSource.remove(0, 3);
        if (material) {
            QString error;
            vertexSource = expandMaterialIncludes(vertexSource, vertexPath, 1, 0, vertexIncludes, error);
            if (!error.isEmpty()) {
                emit glslDiagnostic(DiagnosticStage::MaterialVertexInclude, vertexPath, error, 0);
                reportError(error);
                return;
            }
        }
        vertexBody = adapt(QString::fromUtf8(vertexSource));
    }
    const int fragmentStartLine = source.left(end + 2).count('\n') + 1;
    auto fragmentSource = body;
    if (material) {
        QString error;
        fragmentSource = expandMaterialIncludes(body, path, fragmentStartLine, 0, includeFiles, error);
        if (!error.isEmpty()) {
            emit glslDiagnostic(DiagnosticStage::MaterialInclude, path, error, 0);
            reportError(error);
            return;
        }
    }
    QHash<QString, int> locations;
    int nextLocation = 1;
    vertexBody = locateVaryings(vertexBody, true, locations, nextLocation);
    const auto fragmentBody = locateVaryings(adapt(QString::fromUtf8(fragmentSource)), false, locations, nextLocation);

    candidate->blockSize = (candidate->blockSize + 15) / 16 * 16;
    block += "};\n";
    const QByteArray compatibility = "#define texture2D texture\n#define textureCube texture\n"
                                     "#define texture2DRect texture\n#define texture2DLod textureLod\n"
                                     "#define texture2DProj textureProj\n";
    const QByteArray declarations = compatibility + block + samplers + helpers + frag;

    // The vertex shader draws as OpenGL does (y up), then turns the picture where the framebuffer asks for it
    QByteArray vertex = "#version 440\n"
                        "layout(location = 0) in vec2 position;\n"
                        "layout(location = 0) out vec2 isf_FragNormCoord;\n" + declarations +
                        "void isf_vertShaderInit() {\n"
                        "    gl_Position = vec4(position, 0., 1.);\n"
                        "    isf_FragNormCoord = position * .5 + .5;\n"
                        "}\n"
                        "#define vv_vertShaderInit isf_vertShaderInit\n" + renames(vertexBody).toUtf8() +
                        "#define main isf_main\n";
    if (vertexPath.isEmpty()) vertex += "void main() { isf_vertShaderInit(); }\n";
    else {
        vertex += "#line 1\n" + vertexBody.toUtf8();
        if (material) vertex += "\nvoid main() { isf_vertShaderInit(); materialVsFunc(isf_FragNormCoord); }\n";
    }
    vertex += "\n#undef main\nvoid main() { isf_main(); gl_Position.y *= isf_ndcFlip; }\n";

    QByteArray fragment = "#version 440\n"
                          "layout(location = 0) in vec2 isf_FragNormCoord;\n"
                          "layout(location = 0) out vec4 _isflab_fragColor;\n"
                          "#define gl_FragColor _isflab_fragColor\n" + declarations +
                          renames(fragmentBody).toUtf8() +
                          "#line " + QByteArray::number(fragmentStartLine) + "\n" + fragmentBody.toUtf8();
    if (material) fragment += "\nvoid main() { gl_FragColor = materialColorForPixel(isf_FragNormCoord); }\n";

    const auto reportCompilerError = [&](const QString &stage, const QString &file, bool hasSource,
                                         const QString &log) {
        int line = 0;
        auto diagnosticFile = file;
        if (hasSource) {
            // glslang writes ERROR: <source string>:<line>: ..., the string empty or a number after #line
            static const QRegularExpression location(R"rx((?:^|\n)\s*ERROR\s*:\s*([^:\n]*):(\d+):)rx");
            const auto match = location.match(log);
            if (match.hasMatch()) {
                const int sourceId = match.captured(1).toInt();
                const auto &files = stage == DiagnosticStage::Vertex ? vertexIncludes : includeFiles;
                if (sourceId == 0) line = match.captured(2).toInt();
                else if (material && sourceId < files.size()) {
                    diagnosticFile = files.at(sourceId);
                    line = match.captured(2).toInt();
                }
            }
        }
        emit glslDiagnostic(stage, diagnosticFile, log, line);
        reportError(stage + " failed" + (log.isEmpty() ? "." : ": " + log));
    };
    QString log;
    candidate->vertex = bakeShader(rhi, vertex, QShader::VertexStage, &log);
    if (!candidate->vertex.isValid()) {
        reportCompilerError(DiagnosticStage::Vertex, vertexPath, !vertexPath.isEmpty(), log.trimmed());
        return;
    }
    candidate->fragment = bakeShader(rhi, fragment, QShader::FragmentStage, &log);
    if (!candidate->fragment.isValid()) {
        reportCompilerError(DiagnosticStage::Fragment, path, true, log.trimmed());
        return;
    }
    program = std::move(candidate);
    reportCompiled();
    if (!missingImages.isEmpty())
        emit glslDiagnostic(DiagnosticStage::MaterialWarning, path,
            "Preview uses substitute textures. Restore these files for the original appearance:\n" +
            missingImages.join('\n'), 0);
}

// Image inputs, IMPORTED images and the transition placeholders, uploaded once after each change.
// Audio inputs get a slot here and are filled by uploadAudioTextures.
bool ShaderEngine::createTextures(QRhiResourceUpdateBatch *updates) {
    imagesDirty = false;
    textures.clear();
    for (auto it = types.cbegin(); it != types.cend(); ++it) {
        if (it.value() != "sampler2D") continue;
        if (std::any_of(passBuffers.begin(), passBuffers.end(),
                        [&](const PassBuffer &buffer) { return buffer.name == it.key(); })) continue;
        if (audioTextures.contains(it.key())) {
            textures.push_back({it.key(), nullptr, false});
            continue;
        }
        auto image = images.value(it.key());
        if (image.isNull() && ISFScanner::classify(header) == ISFType::Transition &&
            (it.key() == "startImage" || it.key() == "endImage"))
            image = TestPatterns::transitionCard(it.key() == "endImage");
        if (image.isNull()) {
            image = QImage(256, 256, QImage::Format_RGBA8888);
            for (int y = 0; y < 256; ++y)
                for (int x = 0; x < 256; ++x)
                    image.setPixelColor(x, y, it.key() == "endImage" ? QColor(y, 80, x) : QColor(x, y, 180));
        }
        const auto pixels = glImage(image);
        auto texture = newTexture(rhi, QRhiTexture::RGBA8, pixels.size());
        if (!texture) {
            program.reset();
            reportError("Could not allocate an image texture: " + it.key());
            return false;
        }
        updates->uploadTexture(texture.get(), pixels);
        const auto imageSettings = header.value("IMPORTED").toObject().value(it.key()).toObject();
        textures.push_back({it.key(), std::move(texture),
                            imageSettings.value("GL_TEXTURE_WRAP").toString() == "REPEAT"});
    }
    return true;
}

// One row per audio channel: the waveform around 0.5, or the FFT magnitudes, resampled to the width the
// input asks for (MAX). A width of 1 holds the RMS level.
void ShaderEngine::uploadAudioTextures(int textureLimit, QRhiResourceUpdateBatch *updates) {
    const bool changed = uploadedAudio != audioFrame;
    for (auto &[name, texture, repeat] : textures) {
        const auto input = audioTextures.constFind(name);
        if (input == audioTextures.cend() || (!changed && texture)) continue;
        const QList<QList<float>> empty;
        const auto &channels = audioFrame ? (input->spectrum ? audioFrame->spectrum : audioFrame->wave) : empty;
        const int height = qMax(1, int(channels.size()));
        const int nativeWidth = input->spectrum ? 1024 : 2048;
        const int width = qMin(textureLimit, input->width > 0 ? input->width : nativeWidth);
        if (!texture || texture->pixelSize() != QSize(width, height))
            texture = newTexture(rhi, QRhiTexture::RGBA32F, QSize(width, height));
        if (!texture) continue;
        QList<float> pixels(width * height * 4, 1.f);
        for (int y = 0; y < height; ++y) {
            const QList<float> silence;
            const auto &samples = y < channels.size() ? channels.at(y) : silence;
            for (int x = 0; x < width; ++x) {
                float value = input->spectrum ? 0.f : 0.5f;
                if (!samples.isEmpty()) {
                    const int start = x * samples.size() / width;
                    const int end = qMax(start + 1, int((x + 1) * samples.size() / width));
                    float sum = 0.f;
                    for (int i = start; i < end; ++i) {
                        const float sample = samples.at(i);
                        sum += !input->spectrum && width == 1 ? sample * sample : sample;
                    }
                    const float mean = sum / (end - start);
                    value = input->spectrum ? mean : width == 1 ? std::sqrt(mean) : 0.5f + 0.5f * mean;
                }
                const auto offset = (y * width + x) * 4;
                pixels[offset] = pixels[offset + 1] = pixels[offset + 2] = qBound(0.f, value, 1.f);
            }
        }
        const QByteArray bytes(reinterpret_cast<const char *>(pixels.constData()), pixels.size() * sizeof(float));
        updates->uploadTexture(texture.get(), QRhiTextureUploadDescription(
            QRhiTextureUploadEntry(0, 0, QRhiTextureSubresourceUploadDescription(bytes))));
    }
    uploadedAudio = audioFrame;
}

void ShaderEngine::render(QRhiCommandBuffer *cb, const QSize &viewportSize, QRhiRenderTarget *screen) {
    if (!rhi || viewportSize.isEmpty()) return;
    if (!shaderInputs.empty()) renderShaderInputs(cb);
    auto *updates = rhi->nextResourceUpdateBatch();
    if (!verticesUploaded) {
        const float triangle[] = {-1, -1, 3, -1, -1, 3};
        updates->uploadStaticBuffer(vertices.get(), triangle);
        verticesUploaded = true;
    }
    const bool drawn = renderPicture(cb, viewportSize, updates);
    if (!screen) {
        if (updates) cb->resourceUpdate(updates);
        return;
    }
    const bool shown = drawn && output && screenBlit.prepare(rhi, screen, output->texture.get(),
        !rhi->isYUpInFramebuffer(), updates ? updates : (updates = rhi->nextResourceUpdateBatch()));
    cb->beginPass(screen, background, {1.0f, 0}, updates);
    if (shown) {
        const QSize fitted = output->size().scaled(screen->pixelSize(), Qt::KeepAspectRatio);
        screenBlit.draw(cb, QRhiViewport((screen->pixelSize().width() - fitted.width()) / 2,
                                         (screen->pixelSize().height() - fitted.height()) / 2,
                                         fitted.width(), fitted.height()));
    }
    cb->endPass();
}

QImage ShaderEngine::renderImage(const QSize &size) {
    if (!rhi) return {};
    QRhiCommandBuffer *cb = nullptr;
    if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) return {};
    render(cb, size);
    QRhiReadbackResult result;
    if (output) {
        auto *updates = rhi->nextResourceUpdateBatch();
        updates->readBackTexture({output->texture.get()}, &result);
        cb->resourceUpdate(updates);
    }
    rhi->endOffscreenFrame(); // completes the read-back
    if (result.data.isEmpty()) return {};
    const QImage pixels(reinterpret_cast<const uchar *>(result.data.constData()), result.pixelSize.width(),
                        result.pixelSize.height(), QImage::Format_RGBA8888);
    return glImage(pixels); // mirrored again: the top row first
}

bool ShaderEngine::ensurePicture(const QSize &size) {
    if (output && output->size() == size) return true;
    if (!output) output = std::make_unique<RhiTarget>();
    const int limit = rhi->resourceLimit(QRhi::TextureSizeMax);
    if (size.width() <= limit && size.height() <= limit && output->create(rhi, QRhiTexture::RGBA8, size)) return true;
    output.reset();
    return false;
}

// The picture of this frame; `updates` is handed to `cb` (and set to null) before the first pass.
bool ShaderEngine::renderPicture(QRhiCommandBuffer *cb, const QSize &viewportSize,
                                 QRhiResourceUpdateBatch *&updates) {
    const QSize size = renderSize(viewportSize);
    if (fxInput && !filterEnabled) {
        if (playing) time += qMin(clock.restart() / 1000.0, 0.25);
        updateVideoInput(updates);
        emit timeChanged(time);
        const auto shader = shaderInputs.find("inputImage");
        QRhiTexture *input = nullptr;
        if (shader != shaderInputs.end() && shader->second->usable) input = shader->second->engine.picture();
        else {
            const auto image = glImage(images.value("inputImage", videoFrame));
            if (image.isNull()) return false;
            if (!unfiltered || unfiltered->pixelSize() != image.size())
                unfiltered = newTexture(rhi, QRhiTexture::RGBA8, image.size());
            if (!unfiltered) return false;
            updates->uploadTexture(unfiltered.get(), image);
            input = unfiltered.get();
        }
        if (!ensurePicture(size) || !inputBlit.prepare(rhi, output->target.get(), input, false, updates)) return false;
        cb->beginPass(output->target.get(), background, {1.0f, 0}, std::exchange(updates, nullptr));
        inputBlit.draw(cb, QRhiViewport(0, 0, size.width(), size.height()));
        cb->endPass();
        return true;
    }
    if (dirty) compile(updates);
    if (!program) return false;
    const int textureLimit = rhi->resourceLimit(QRhi::TextureSizeMax);
    QHash<QString, double> variables;
    for (auto it = values.cbegin(); it != values.cend(); ++it) {
        bool numeric = false;
        const double value = it.value().toDouble(&numeric);
        if (numeric) variables.insert(it.key(), value);
    }
    variables.insert("WIDTH", size.width());
    variables.insert("HEIGHT", size.height());
    const auto dimension = [&](const QJsonValue &expression, int fallback) {
        if (expression.isUndefined()) return fallback;
        const double value = expression.isDouble() ? expression.toDouble()
            : evaluateDimension(expression.toString(), variables);
        return std::isfinite(value) && value <= textureLimit && value >= 0
            ? qMax(1, int(value)) : 0;
    };
    const auto rejectBuffers = [&](const QString &message) {
        if (bufferError == message) return;
        bufferError = message;
        reportError(message);
    };
    if (!fixedRenderSize.isEmpty() && (size.width() > textureLimit || size.height() > textureLimit)) {
        rejectBuffers("Fixed resolution exceeds the GPU texture limit.");
        return false;
    }
    constexpr qint64 bufferBudget = 256LL * 1024 * 1024;
    qint64 bytes = fixedRenderSize.isEmpty() ? 0 : qint64(size.width()) * size.height() * 4;
    for (auto &buffer : passBuffers) {
        buffer.size = QSize(dimension(buffer.width, size.width()), dimension(buffer.height, size.height()));
        if (buffer.size.isEmpty() || buffer.size.width() > textureLimit || buffer.size.height() > textureLimit) {
            rejectBuffers("Invalid buffer dimensions for pass: " + buffer.name);
            return false;
        }
        bytes += qint64(buffer.size.width()) * buffer.size.height() * (buffer.floatingPoint ? 32 : 8);
    }
    if (bytes > bufferBudget) {
        rejectBuffers("Preview buffers exceed 256 MiB. Try a smaller render size.");
        return false;
    }
    if (!bufferError.isEmpty()) {
        bufferError.clear();
        reportCompiled();
    }
    // Release all obsolete buffers before allocating replacements.
    for (auto &buffer : passBuffers)
        if (buffer.read && buffer.read->size() != buffer.size) {
            buffer.read.reset();
            buffer.write.reset();
        }
    const bool resized = !output || output->size() != size;
    if (fixedOutputError) return false;
    if (!ensurePicture(size)) {
        if (!fixedRenderSize.isEmpty()) fixedOutputError = true;
        reportError("Fixed resolution unavailable. Try a smaller size or switch to Auto.");
        return false;
    }
    if (resized && !fixedRenderSize.isEmpty()) reportCompiled();

    if (imagesDirty && !createTextures(updates)) return false;
    if (!audioTextures.isEmpty()) uploadAudioTextures(textureLimit, updates);
    const float delta = playing && frame > 0 ? qMin(clock.restart() / 1000.0, 0.25) : 0.0;
    if (delta == 0) clock.restart();
    time += delta;
    updateVideoInput(updates);
    const auto now = QDateTime::currentDateTime();

    // The values every pass shares
    QByteArray block(program->blockSize, 0);
    const auto write = [&](QByteArray &to, const QString &name, const void *data, int bytes) {
        const auto offset = program->offsets.constFind(name);
        if (offset != program->offsets.cend()) std::memcpy(to.data() + *offset, data, size_t(bytes));
    };
    const auto writeFloats = [&](QByteArray &to, const QString &name, std::initializer_list<float> values) {
        write(to, name, values.begin(), int(values.size() * sizeof(float)));
    };
    const auto writeInt = [&](QByteArray &to, const QString &name, qint32 value) {
        write(to, name, &value, sizeof value);
    };
    writeFloats(block, "TIME", {float(time)});
    writeFloats(block, "CLOCK_TIME", {float(materialClock.elapsed() / 1000.0)});
    writeFloats(block, "TIMEDELTA", {delta});
    writeInt(block, "FRAMEINDEX", frame);
    writeFloats(block, "isf_ndcFlip", {rhiNdcFlip(rhi)});
    writeFloats(block, "DATE", {float(now.date().year()), float(now.date().month()), float(now.date().day()),
                                now.time().msecsSinceStartOfDay() / 1000.f});
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto type = types.value(it.key());
        if (type == "float") writeFloats(block, it.key(), {value(it.key()).toFloat()});
        else if (type == "int" || type == "bool") writeInt(block, it.key(), it.value().toInt());
        else if (type == "vec2") {
            const auto v = it.value().value<QVector2D>();
            writeFloats(block, it.key(), {v.x(), v.y()});
        } else if (type == "vec3") {
            const auto v = it.value().value<QVector3D>();
            writeFloats(block, it.key(), {v.x(), v.y(), v.z()});
        } else if (type == "vec4") {
            const auto v = it.value().value<QVector4D>();
            writeFloats(block, it.key(), {v.x(), v.y(), v.z(), v.w()});
        }
    }
    for (const auto &[name, result] : generators.evaluate({values, eventCounts, materialChoices, time, delta}))
        writeFloats(block, name, {float(result)});

    const auto fail = [&](const QString &message) {
        for (auto &buffer : passBuffers) {
            buffer.read.reset();
            buffer.write.reset();
        }
        program.reset();
        reportError(message);
        return false;
    };
    std::vector<RhiTarget *> cleared;
    for (auto &buffer : passBuffers) {
        if (!buffer.read) {
            const auto format = buffer.floatingPoint ? QRhiTexture::RGBA32F : QRhiTexture::RGBA8;
            buffer.read = std::make_unique<RhiTarget>();
            buffer.write = std::make_unique<RhiTarget>();
            if (!buffer.read->create(rhi, format, buffer.size) || !buffer.write->create(rhi, format, buffer.size))
                return fail("Could not allocate preview pass buffers.");
            cleared.push_back(buffer.read.get());
        } else if (resetHistory || !buffer.persistent) {
            cleared.push_back(buffer.read.get());
        }
    }
    resetHistory = false;
    cb->resourceUpdate(std::exchange(updates, nullptr));
    for (RhiTarget *target : cleared) {
        cb->beginPass(target->target.get(), QColor(0, 0, 0, 0), {1.0f, 0});
        cb->endPass();
    }

    for (size_t i = 0; i < renderPasses.size(); ++i) {
        auto &pass = renderPasses[i];
        PassBuffer *buffer = pass.buffer < 0 ? nullptr : &passBuffers[size_t(pass.buffer)];
        const bool last = i + 1 == renderPasses.size();
        if (!buffer && !last) continue; // the picture is the last pass's: this one would be drawn over
        const auto passSize = buffer ? buffer->size : size;
        QByteArray passBlock = block;
        writeInt(passBlock, "PASSINDEX", int(i));
        writeFloats(passBlock, "RENDERSIZE", {float(passSize.width()), float(passSize.height())});
        // What each sampler shows in this pass, in binding order
        QList<QRhiShaderResourceBinding> bindings;
        QVector<quint64> bound;
        if (!pass.uniforms) {
            pass.uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, program->blockSize));
            if (!pass.uniforms->create()) return fail("Could not allocate the shader's values.");
        }
        bindings << QRhiShaderResourceBinding::uniformBuffer(0,
            QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage, pass.uniforms.get());
        for (int unit = 0; unit < program->samplers.size(); ++unit) {
            const auto &name = program->samplers.at(unit);
            QRhiTexture *texture = nullptr;
            bool repeat = false;
            for (const auto &input : passBuffers)
                if (input.name == name) texture = input.read->texture.get();
            const bool drawnByPass = texture;
            for (const auto &entry : textures)
                if (entry.name == name) {
                    texture = entry.texture.get();
                    repeat = entry.repeat;
                }
            const auto shader = shaderInputs.find(name);
            if (!drawnByPass && shader != shaderInputs.end() && shader->second->usable) {
                texture = shader->second->engine.picture();
                repeat = false;
            }
            if (!texture) return fail("Missing texture: " + name);
            writeFloats(passBlock, "_isflab_size_" + name,
                        {float(texture->pixelSize().width()), float(texture->pixelSize().height())});
            bindings << QRhiShaderResourceBinding::sampledTexture(unit + 1,
                QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                texture, (repeat ? repeatSampler : clampSampler).get());
            bound << texture->globalResourceId();
        }
        if (!pass.bindings) {
            pass.bindings.reset(rhi->newShaderResourceBindings());
            pass.bindings->setBindings(bindings.cbegin(), bindings.cend());
            if (!pass.bindings->create()) return fail("Could not bind the shader's resources.");
            pass.bound = bound;
        } else if (pass.bound != bound) {
            pass.bindings->setBindings(bindings.cbegin(), bindings.cend());
            pass.bindings->updateResources();
            pass.bound = bound;
        }
        RhiTarget *target = buffer ? buffer->write.get() : output.get();
        if (!pass.pipeline) {
            pass.pipeline.reset(rhi->newGraphicsPipeline());
            pass.pipeline->setShaderStages({{QRhiShaderStage::Vertex, program->vertex},
                                            {QRhiShaderStage::Fragment, program->fragment}});
            QRhiVertexInputLayout layout;
            layout.setBindings({{2 * sizeof(float)}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float2, 0}});
            pass.pipeline->setVertexInputLayout(layout);
            pass.pipeline->setShaderResourceBindings(pass.bindings.get());
            pass.pipeline->setRenderPassDescriptor(target->pass.get());
            if (!pass.pipeline->create()) {
                const QString message = "The graphics driver could not build this shader.";
                emit glslDiagnostic(DiagnosticStage::Linking, {}, message, 0);
                return fail(DiagnosticStage::Linking + " failed: " + message);
            }
        }
        auto *upload = rhi->nextResourceUpdateBatch();
        upload->updateDynamicBuffer(pass.uniforms.get(), 0, quint32(passBlock.size()), passBlock.constData());
        const QColor clear = buffer ? QColor(0, 0, 0, 0) : background;
        cb->beginPass(target->target.get(), clear, {1.0f, 0}, upload);
        cb->setGraphicsPipeline(pass.pipeline.get());
        cb->setViewport(QRhiViewport(0, 0, passSize.width(), passSize.height()));
        cb->setShaderResources(pass.bindings.get());
        const QRhiCommandBuffer::VertexInput input(vertices.get(), 0);
        cb->setVertexInput(0, 1, &input);
        cb->draw(3);
        cb->endPass();
        if (!buffer) continue;
        std::swap(buffer->read, buffer->write);
        if (!last) continue;
        // A last pass with a target: its buffer is the picture
        auto *copy = rhi->nextResourceUpdateBatch();
        if (!bufferBlit.prepare(rhi, output->target.get(), buffer->read->texture.get(), false, copy)) {
            copy->release();
            return fail("Could not show the last pass.");
        }
        cb->beginPass(output->target.get(), background, {1.0f, 0}, copy);
        bufferBlit.draw(cb, QRhiViewport(0, 0, size.width(), size.height()));
        cb->endPass();
    }
    // Paused, the next frame starts from the same history. Drawn into twice, a buffer no longer has it: it goes on.
    if (!playing)
        for (auto &buffer : passBuffers)
            if (buffer.persistent && buffer.draws == 1) std::swap(buffer.read, buffer.write);
    if (outputManager.active()) // the picture as rendered, before it is fitted on the screen
        outputManager.publish(rhi, cb, output->texture.get());
    // An event input is true for exactly one frame.
    for (auto event = eventCounts.keyBegin(); event != eventCounts.keyEnd(); ++event) values[*event] = false;
    if (playing) ++frame;
    emit timeChanged(time);
    return true;
}
