#include "physics/contactForce.hpp"

#include <cmath>

namespace
{
    double springDepth(double depth, double maxDepth)
    {
        return depth < maxDepth ? depth : maxDepth;
    }
}

Vector2D ContactForce::hold(Vector2D anchor, Vector2D handle, Vector2D velocity, double stiffness, double damping,
    double maxDepth)
{
    const auto error = anchor - handle;
    const auto depth = error.length();
    const auto spring = depth > maxDepth ? error * (maxDepth / depth) : error;
    return spring * stiffness - velocity * damping;
}

Vector2D ContactForce::wall(Vector2D anchor, Vector2D handle, Vector2D velocity, double stiffness, double damping,
    double maxDepth)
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
    const auto magnitude = springDepth(depth, maxDepth) * stiffness - speed * damping;
    return magnitude > 0 ? normal * magnitude : Vector2D(0, 0);
}

double ContactForce::springEnergy(double depth, double stiffness, double maxDepth)
{
    if (!(depth > 0))
    {
        return 0;
    }
    if (depth <= maxDepth)
    {
        return 0.5 * stiffness * depth * depth;
    }
    // constant force beyond maxDepth
    return 0.5 * stiffness * maxDepth * maxDepth + stiffness * maxDepth * (depth - maxDepth);
}

Vector2D ContactForce::pushOnly(Vector2D force, Vector2D normal)
{
    const auto into = force * normal;
    return into < 0 ? force - normal * into : force;
}
