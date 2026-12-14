#include "view_transformation.hpp"

void ViewTransformation::update(int outerWidth, int outerHeight, int innerWidth, int innerHeight) {
    if (outerWidth <= 0 || outerHeight <= 0 || innerWidth <= 0 || innerHeight <= 0) {
        viewOffsetX = 0;
        viewOffsetY = 0;
        viewWidth = 0;
        viewHeight = 0;
        aspect = 1.0f;
        sceneScaleX = 1.0f;
        sceneScaleY = 1.0f;
        sceneOffsetX = 0.0f;
        sceneOffsetY = 0.0f;
        return;
    }

    aspect = std::min(static_cast<float>(outerWidth) / innerWidth,
                      static_cast<float>(outerHeight) / innerHeight);
    viewWidth = static_cast<int>(std::ceil(innerWidth * aspect));
    viewHeight = static_cast<int>(std::ceil(innerHeight * aspect));
    viewOffsetX = static_cast<int>((outerWidth - innerWidth * aspect) * 0.5f);
    viewOffsetY = static_cast<int>((outerHeight - innerHeight * aspect) * 0.5f);
    sceneScaleX = (innerWidth * aspect) / outerWidth;
    sceneScaleY = (innerHeight * aspect) / outerHeight;
    sceneOffsetX = (innerWidth - innerWidth * sceneScaleX) * 0.5f;
    sceneOffsetY = (innerHeight - innerHeight * sceneScaleY) * 0.5f;
}
