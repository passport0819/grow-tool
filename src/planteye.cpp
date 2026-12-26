#include "planteye.h"

#include <QFile>
#include <QVector>
#include <cmath>
#include <cstring>

#include "platform.h"

#ifdef CALMAG_ONNX
#include <onnxruntime_cxx_api.h>
#endif

// Free test pictures, 24.12.2026: 40 everyday photos (COCO) lay between
// -0.114 and -0.015, 48 of cannabis (iNaturalist, Wikimedia Commons) between
// -0.032 and 0.091, 52 of other plants between -0.057 and 0.055. So 36 of the
// 40 are sorted out and none of the 48; 29 of the 48 go to their day unasked,
// as would 4 of the 52. The user is asked about the rest.
const double PlantEye::SurelyNot = -0.04;
const double PlantEye::SurelyPlants = 0;

QString PlantEye::modelPath() { return Platform::dataDirectory() + "/models/siglip2-base-patch16-224-vision-uint8.onnx"; }

#ifdef CALMAG_ONNX

namespace {
constexpr int Side = 224, Length = 768;

// How alike two directions are; b has the length 1.
double alike(const float *a, double length, const float *b) {
    double sum = 0;
    for (int i = 0; i < Length; ++i)
        sum += double(a[i]) * double(b[i]);
    return sum / length;
}
}

struct PlantEye::Private {
    QString model;
    QVector<float> words;   // one sentence after the other
    int plants = 0, count = 0;   // the first ones are of the plants
    Ort::Env env{ORT_LOGGING_LEVEL_ERROR, "calmag"};
    std::unique_ptr<Ort::Session> session;
};

std::unique_ptr<PlantEye> PlantEye::open(const QString &model) {
    QFile words(":/plant-words.bin");
    if (!QFile::exists(model) || !words.open(QIODevice::ReadOnly))
        return nullptr;
    const QByteArray data = words.readAll();
    qint32 counts[2] = {0, 0};
    if (data.size() < qsizetype(sizeof counts))
        return nullptr;
    std::memcpy(counts, data.constData(), sizeof counts);
    const qsizetype numbers = qsizetype(counts[0] + counts[1]) * Length;
    if (counts[0] < 1 || counts[1] < 1 || data.size() != qsizetype(sizeof counts) + numbers * qsizetype(sizeof(float)))
        return nullptr;
    try {
        auto d = std::make_unique<Private>();
        // Arch's build has nothing that could send any; others might.
        d->env.DisableTelemetryEvents();
        d->model = model;
        d->plants = counts[0];
        d->count = counts[0] + counts[1];
        d->words.resize(numbers);
        std::memcpy(d->words.data(), data.constData() + sizeof counts, size_t(numbers) * sizeof(float));
        return std::unique_ptr<PlantEye>(new PlantEye(std::move(d)));
    } catch (const Ort::Exception &) {
        return nullptr;
    }
}

double PlantEye::look(const QImage &image) {
    if (image.isNull())
        return qQNaN();
    try {
        if (!d->session) {
            Ort::SessionOptions options;
            options.SetIntraOpNumThreads(2);   // the desktop goes on beside it
            d->session = std::make_unique<Ort::Session>(d->env, QFile::encodeName(d->model).constData(), options);
        }
        // The whole picture as a square, as the model learned it.
        const QImage small = image.scaled(Side, Side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB888);
        QVector<float> pixels(3 * Side * Side);
        for (int y = 0; y < Side; ++y) {
            const uchar *line = small.constScanLine(y);
            for (int x = 0; x < Side; ++x)
                for (int c = 0; c < 3; ++c)
                    pixels[(c * Side + y) * Side + x] = float(line[3 * x + c]) / 127.5f - 1.f;
        }
        const int64_t shape[] = {1, 3, Side, Side};
        const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const Ort::Value input = Ort::Value::CreateTensor<float>(memory, pixels.data(), size_t(pixels.size()), shape, 4);
        const char *inputs[] = {"pixel_values"}, *outputs[] = {"pooler_output"};
        const auto result = d->session->Run(Ort::RunOptions{nullptr}, inputs, &input, 1, outputs, 1);
        if (result.at(0).GetTensorTypeAndShapeInfo().GetElementCount() != Length)
            return qQNaN();
        const float *seen = result[0].GetTensorData<float>();
        const double length = std::sqrt(alike(seen, 1, seen));
        double best[2] = {-1, -1};
        for (int i = 0; i < d->count; ++i) {
            double &one = best[i < d->plants ? 0 : 1];
            one = std::max(one, alike(seen, length, d->words.constData() + qsizetype(i) * Length));
        }
        return best[0] - best[1];
    } catch (const Ort::Exception &) {
        return qQNaN();
    }
}

void PlantEye::rest() { d->session.reset(); }

#else

struct PlantEye::Private {};
std::unique_ptr<PlantEye> PlantEye::open(const QString &) { return nullptr; }
double PlantEye::look(const QImage &) { return qQNaN(); }
void PlantEye::rest() {}

#endif

PlantEye::PlantEye(std::unique_ptr<Private> p) : d(std::move(p)) {}
PlantEye::~PlantEye() = default;
