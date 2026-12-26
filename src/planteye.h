#pragma once

#include <QImage>
#include <QString>
#include <memory>

// Tells whether a photo shows cannabis plants, on this computer alone: the
// picture half of Google's SigLIP 2 (base, 16 px patches, 224 px, 8 bit; the
// Apache licence) says what a photo looks like, and that is held against
// sentences such as "a photo of a cannabis plant" and "a photo of a person",
// worked out once by tools/plant-words.py and kept in plant-words.bin.
//
// Without the ONNX runtime at build time or without the model's file there is
// no eye, and the user is asked about every photo.
class PlantEye {
public:
    // How much more a photo looks like the plants than like anything else.
    // Measured with test pictures, see the values.
    static const double SurelyNot, SurelyPlants;

    // ~/.local/share/calmag/models/…
    static QString modelPath();
    // Null when it cannot see.
    static std::unique_ptr<PlantEye> open(const QString &model = modelPath());
    ~PlantEye();

    // About -0.2..0.2, the higher the surer; NaN when it failed. One picture
    // at a time. Loads the model when needed (about 100 MB of memory).
    double look(const QImage &image);
    // Lets go of the model until the next picture.
    void rest();

private:
    struct Private;
    explicit PlantEye(std::unique_ptr<Private> d);
    std::unique_ptr<Private> d;
};
