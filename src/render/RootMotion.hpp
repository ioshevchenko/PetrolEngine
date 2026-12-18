#ifndef PETROLENGINE_ROOTMOTION_HPP
#define PETROLENGINE_ROOTMOTION_HPP

#include <cmath>

namespace render {

// Rigid transform used by the DELTA root path: x -> rot * x + pos, Hamilton quaternion (same
// convention as core::math::Quaternion: a*b applies b first). The original matrices are row-vector
// (p' = p * M1 * M2 applies M1 first); `then` below keeps that reading explicit.
// Doubles on purpose: offsets accumulate once per loop cycle.
struct RigidXf {
    double qx = 0, qy = 0, qz = 0, qw = 1;
    double px = 0, py = 0, pz = 0;

    static RigidXf identity() { return {}; }

    [[nodiscard]] static RigidXf make(double qx, double qy, double qz, double qw,
                                      double px, double py, double pz) {
        RigidXf r; r.qx = qx; r.qy = qy; r.qz = qz; r.qw = qw; r.px = px; r.py = py; r.pz = pz;
        return r;
    }
    static void qmul(const double a[4], const double b[4], double o[4]) {
        o[0] = a[3]*b[0] + a[0]*b[3] + a[1]*b[2] - a[2]*b[1];
        o[1] = a[3]*b[1] - a[0]*b[2] + a[1]*b[3] + a[2]*b[0];
        o[2] = a[3]*b[2] + a[0]*b[1] - a[1]*b[0] + a[2]*b[3];
        o[3] = a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2];
    }
    void rotate(double x, double y, double z, double& ox, double& oy, double& oz) const {
        // v + 2w(q x v) + 2 q x (q x v)
        const double tx = 2*(qy*z - qz*y), ty = 2*(qz*x - qx*z), tz = 2*(qx*y - qy*x);
        ox = x + qw*tx + (qy*tz - qz*ty);
        oy = y + qw*ty + (qz*tx - qx*tz);
        oz = z + qw*tz + (qx*ty - qy*tx);
    }
    [[nodiscard]] RigidXf inverse() const {
        RigidXf r;
        r.qx = -qx; r.qy = -qy; r.qz = -qz; r.qw = qw;
        double x, y, z;
        r.rotate(px, py, pz, x, y, z);
        r.px = -x; r.py = -y; r.pz = -z;
        return r;
    }
    // this applied AFTER `first` (function composition this o first). Row-vector: first * this.
    [[nodiscard]] RigidXf after(const RigidXf& first) const {
        RigidXf r;
        const double a[4] = {qx, qy, qz, qw}, b[4] = {first.qx, first.qy, first.qz, first.qw};
        double o[4];
        qmul(a, b, o);
        r.qx = o[0]; r.qy = o[1]; r.qz = o[2]; r.qw = o[3];
        double x, y, z;
        rotate(first.px, first.py, first.pz, x, y, z);
        r.px = x + px; r.py = y + py; r.pz = z + pz;
        return r;
    }
};

} // namespace render

#endif
