#pragma once
#include <cmath>

namespace WarsBots::HqProbe
{
// Values from the MP TACGun and TACGunProjectile XML. Use the low in-game
// trajectory; aim and damage remain subject to the actual weapon and physics.
constexpr float Speed = 40.f, Gravity = 9.8f, BlastRadius = 50.f;
inline bool Aim(float horizontal, float height, float& flight, float& rise)
{
    if (horizontal < BlastRadius + 10.f || horizontal > 132.f) return false;
    const float v2 = Speed * Speed;
    const float d = v2 * v2 - Gravity * (Gravity * horizontal * horizontal + 2.f * height * v2);
    if (d < 0.f) return false;
    float slope = (v2 - std::sqrt(d)) / (Gravity * horizontal);
    flight = horizontal * std::sqrt(1.f + slope * slope) / Speed;
    rise = .5f * Gravity * flight * flight;
    return std::isfinite(rise);
}

inline bool Ready(int pp, int price, float power, bool own, bool reachable)
{
    return price > 0 && pp >= price && power >= 100.f && own && reachable;
}
}
