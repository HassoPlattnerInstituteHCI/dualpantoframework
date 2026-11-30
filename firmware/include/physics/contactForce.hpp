#pragma once

#include <cmath>

#include "utils/vector.hpp"

/*
Spring damper forces between the handle and a virtual point it is held at (the god object, or the tether).
A spring alone stores the energy of the handle and gives it back, with the delay of the loop it even adds some,
so the handle bounces. The damper takes the energy out. Its gain is per mm/s, so it doesn't depend on the frame rate.
*/
namespace ContactForce
{
    // The spring force stops growing beyond maxDepth (mm). The motors are at their limit there anyway, and
    // a spring that takes all of their power leaves nothing for the damping. The god object passes the depth
    // of a maximum force, so softer handles reach the same force.
    // Holds the handle at the anchor (freeze): spring towards it, damping against any motion.
    Vector2D hold(Vector2D anchor, Vector2D handle, Vector2D velocity, double stiffness, double damping,
        double maxDepth = INFINITY);

    // Wall contact, the anchor is the god object on the wall surface. Only the motion across the wall is damped,
    // so sliding along it stays free, and the wall only ever pushes the handle out, it never pulls it in.
    Vector2D wall(Vector2D anchor, Vector2D handle, Vector2D velocity, double stiffness, double damping,
        double maxDepth = INFINITY);

    // force * mm stored in the spring at this depth
    double springEnergy(double depth, double stiffness, double maxDepth = INFINITY);

    // removes a pull into the wall (normal points out of it), what is left only pushes out or slides along
    Vector2D pushOnly(Vector2D force, Vector2D normal);
}
