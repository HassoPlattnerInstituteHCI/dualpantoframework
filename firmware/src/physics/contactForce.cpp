#include "physics/contactForce.hpp"

#include <cmath>

Vector2D ContactForce::hold(Vector2D anchor, Vector2D handle, Vector2D velocity, double stiffness, double damping)
{
    return (anchor - handle) * stiffness - velocity * damping;
}

Vector2D ContactForce::wall(Vector2D anchor, Vector2D handle, Vector2D velocity, double stiffness, double damping)
{
    const auto error = anchor - handle;
    const auto depth = error.length();
    if (!(depth > 1e-9))
    {
        // not in the wall (or invalid positions)
        return Vector2D(0, 0);
    }
    // out of the wall
    const auto normal = error * (1 / depth);
    // moving out is positive, into the wall negative
    const auto speed = velocity * normal;
    const auto magnitude = depth * stiffness - speed * damping;
    return magnitude > 0 ? normal * magnitude : Vector2D(0, 0);
}
