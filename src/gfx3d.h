/*
 * gfx3d.h - the small 3D math library the world renderer needs: vectors,
 * a column-major 4x4 matrix, perspective/look-at and block-space helpers.
 * Deliberately tiny: no quaternions, no scene graph.
 */
#ifndef MC_GFX3D_H
#define MC_GFX3D_H

#include <stdbool.h>

typedef struct {
    float x, y, z;
} Vec3;

typedef struct {
    float m[16]; /* column-major, like OpenGL wants it */
} Mat4;

Vec3 vec3(float x, float y, float z);
Vec3 vec3_add(Vec3 a, Vec3 b);
Vec3 vec3_sub(Vec3 a, Vec3 b);
Vec3 vec3_scale(Vec3 a, float s);
/* Linear blend: a at t=0, b at t=1. */
Vec3 vec3_mix(Vec3 a, Vec3 b, float t);
float vec3_dot(Vec3 a, Vec3 b);
Vec3 vec3_cross(Vec3 a, Vec3 b);
Vec3 vec3_norm(Vec3 a);

Mat4 mat4_identity(void);
Mat4 mat4_mul(Mat4 a, Mat4 b);
Mat4 mat4_perspective(float fovy_deg, float aspect, float znear, float zfar);
/* Axis-aligned orthographic box, used by the sun's shadow camera. */
Mat4 mat4_ortho(float l, float r, float b, float t, float znear, float zfar);
Mat4 mat4_look_at(Vec3 eye, Vec3 center, Vec3 up);
Mat4 mat4_translate(float x, float y, float z);

/* Combined rotation for a first-person camera: yaw around +Y, then pitch. */
Mat4 mat4_camera_rot(float yaw_deg, float pitch_deg);

/* Projection helper: world point -> screen pixels (origin top-left). */
bool gfx3d_project(Mat4 view, Mat4 proj, Vec3 p, float *sx, float *sy);

#endif /* MC_GFX3D_H */
