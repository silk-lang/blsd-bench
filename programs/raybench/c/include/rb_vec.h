/* Binary64 vector math in the exact operation order of spec m1.1. */
#ifndef RB_VEC_H
#define RB_VEC_H

#include "rb_common.h"

typedef struct {
    double x, y, z;
} Vec3;

#define RB_PI 3.141592653589793
#define RB_TMIN 1e-9
#define RB_TMAX 1e30

Vec3 v3(double x, double y, double z);
Vec3 v3_sub(Vec3 a, Vec3 b);
double v3_dot(Vec3 a, Vec3 b);
Vec3 v3_cross(Vec3 a, Vec3 b);
double v3_length(Vec3 a);
Vec3 v3_normalize(Vec3 a);
double rb_tan_half_fov(double fov_deg);

#endif
