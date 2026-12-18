#pragma once

namespace copvr {
// The signed basis also handles uniform scale and animated HUD attachments.
template<class Matrix>
inline bool reversesWinding(const Matrix& m) {
    return m.i.x*(m.j.y*m.k.z-m.j.z*m.k.y)
         + m.i.y*(m.j.z*m.k.x-m.j.x*m.k.z)
         + m.i.z*(m.j.x*m.k.y-m.j.y*m.k.x) < 0.f;
}

// Model space <-> the proper rigid frame used by tracking and physics.
// Both conversions are their own inverse.
template<class Vector>
inline Vector weaponLocalPoint(Vector point,bool mirror) {
    if(mirror) point.x=-point.x;
    return point;
}

template<class Matrix>
inline Matrix weaponFrame(Matrix pose,bool mirror) {
    if(mirror) pose.i.invert();
    return pose;
}

// S * animatedDelta * S. Keeps a physical wrist right-handed while it
// follows an articulated model part on the opposite side.
template<class Matrix>
inline Matrix weaponMotion(Matrix pose,bool mirror) {
    if(mirror) {
        pose.i.y=-pose.i.y;
        pose.i.z=-pose.i.z;
        pose.j.x=-pose.j.x;
        pose.k.x=-pose.k.x;
        pose.c.x=-pose.c.x;
    }
    return pose;
}

inline int weaponModelSide(int physicalSide,bool mirror) {
    return mirror ? 1-physicalSide : physicalSide;
}
}
