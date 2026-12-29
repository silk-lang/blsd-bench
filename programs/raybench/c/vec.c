#include "rb_common.h"

#include <math.h>

#include "rb_vec.h"

Vec3 v3(double x, double y, double z)
{
    Vec3 r;
    r.x = x;
    r.y = y;
    r.z = z;
    return r;
}

Vec3 v3_sub(Vec3 a, Vec3 b)
{
    return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

double v3_dot(Vec3 a, Vec3 b)
{
    double xy = a.x * b.x + a.y * b.y;
    double z = a.z * b.z;
    return xy + z;
}

Vec3 v3_cross(Vec3 a, Vec3 b)
{
    return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

double v3_length(Vec3 a)
{
    return sqrt(v3_dot(a, a));
}

Vec3 v3_normalize(Vec3 a)
{
    double l = v3_length(a);
    return v3(a.x / l, a.y / l, a.z / l);
}

double rb_tan_half_fov(double fov_deg)
{
    double sa[11], ca[11];
    double c = RB_PI / 360.0;
    double x = fov_deg * c;
    double x2 = x * x;
    double ps, pc;
    int k;
    sa[0] = 1.0;
    ca[0] = 1.0;
    for (k = 1; k <= 10; k++) {
        long ds = -((2L * k) * (2L * k + 1));
        long dc = -((2L * k - 1) * (2L * k));
        sa[k] = sa[k - 1] / (double)ds;
        ca[k] = ca[k - 1] / (double)dc;
    }
    ps = sa[10];
    pc = ca[10];
    for (k = 9; k >= 0; k--) {
        ps = ps * x2 + sa[k];
        pc = pc * x2 + ca[k];
    }
    return (x * ps) / pc;
}
