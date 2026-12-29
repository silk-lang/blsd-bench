#include "rb_common.h"

#include "rb_camera.h"

void camera_init(Camera *cam, const Scene *sc)
{
    const CameraDesc *cd = &sc->camera;
    cam->eye = cd->eye;
    cam->w = v3_normalize(v3_sub(cd->eye, cd->look));
    cam->u = v3_normalize(v3_cross(cd->up, cam->w));
    cam->v = v3_cross(cam->w, cam->u);
    cam->h = rb_tan_half_fov(cd->fov);
    cam->width = (double)sc->width;
    cam->height = (double)sc->height;
    cam->aspect = cam->width / cam->height;
}

Ray camera_ray(const Camera *cam, int i, int j, double sx, double sy)
{
    Ray r;
    double px = (((2.0 * ((double)i + sx)) / cam->width) - 1.0) * cam->h * cam->aspect;
    double py = (1.0 - ((2.0 * ((double)j + sy)) / cam->height)) * cam->h;
    Vec3 u = cam->u, v = cam->v, w = cam->w;
    Vec3 d = v3((u.x * px + v.x * py) - w.x,
                (u.y * px + v.y * py) - w.y,
                (u.z * px + v.z * py) - w.z);
    r.o = cam->eye;
    r.d = v3_normalize(d);
    return r;
}
