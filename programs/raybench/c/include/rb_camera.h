/* Pinhole camera and primary rays (spec m1.1, "Camera and primary rays"). */
#ifndef RB_CAMERA_H
#define RB_CAMERA_H

#include "rb_common.h"
#include "rb_scene.h"
#include "rb_vec.h"

typedef struct {
    Vec3 eye, u, v, w;
    double h, width, height, aspect;
} Camera;

typedef struct {
    Vec3 o, d;
} Ray;

void camera_init(Camera *cam, const Scene *sc);
Ray camera_ray(const Camera *cam, int i, int j, double sx, double sy);

#endif
