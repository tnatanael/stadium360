// stadium360: só o Ship::Math::clamp que o Fast3D usa (libultraship utils/Utils.cpp:11-14).
#pragma once
namespace Ship {
namespace Math {
inline float clamp(float d, float min, float max) {
    const float t = d < min ? min : d;
    return t > max ? max : t;
}
} // namespace Math
} // namespace Ship
