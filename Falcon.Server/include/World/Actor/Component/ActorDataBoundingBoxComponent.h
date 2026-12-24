#pragma once

// what the clients are told of the box: the size of the definition and the scale apart, the box is their product
struct ActorDataBoundingBoxComponent {
    static constexpr bool in_place_delete = true;

    float mScale = 1.0f;
    float mWidth = 0.0f;
    float mHeight = 0.0f;
};
