#include "gfx3d.h"

#include "ui.h"

#include <math.h>

Vec3 vec3(float x, float y, float z)
{
    Vec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

Vec3 vec3_add(Vec3 a, Vec3 b)
{
    return vec3(a.x + b.x, a.y + b.y, a.z + b.z);
}

Vec3 vec3_sub(Vec3 a, Vec3 b)
{
    return vec3(a.x - b.x, a.y - b.y, a.z - b.z);
}

Vec3 vec3_scale(Vec3 a, float s)
{
    return vec3(a.x * s, a.y * s, a.z * s);
}

Vec3 vec3_mix(Vec3 a, Vec3 b, float t)
{
    return vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

float vec3_dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 vec3_cross(Vec3 a, Vec3 b)
{
    return vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

Vec3 vec3_norm(Vec3 a)
{
    float len = sqrtf(vec3_dot(a, a));
    if (len < 1e-6f) {
        return vec3(0.0f, 0.0f, 0.0f);
    }
    return vec3_scale(a, 1.0f / len);
}

Mat4 mat4_identity(void)
{
    Mat4 r;
    int i;
    for (i = 0; i < 16; ++i) {
        r.m[i] = (i % 5 == 0) ? 1.0f : 0.0f;
    }
    return r;
}

Mat4 mat4_mul(Mat4 a, Mat4 b)
{
    Mat4 r;
    int c;
    int row;
    for (c = 0; c < 4; ++c) {
        for (row = 0; row < 4; ++row) {
            float sum = 0.0f;
            int k;
            for (k = 0; k < 4; ++k) {
                sum += a.m[k * 4 + row] * b.m[c * 4 + k];
            }
            r.m[c * 4 + row] = sum;
        }
    }
    return r;
}

Mat4 mat4_perspective(float fovy_deg, float aspect, float znear, float zfar)
{
    Mat4 r = mat4_identity();
    float f = 1.0f / tanf(fovy_deg * MC_PI / 360.0f);
    if (aspect < 0.0001f) {
        aspect = 1.0f;
    }
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (zfar + znear) / (znear - zfar);
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zfar * znear) / (znear - zfar);
    r.m[15] = 0.0f;
    return r;
}

Mat4 mat4_ortho(float l, float r, float b, float t, float znear, float zfar)
{
    Mat4 m = mat4_identity();
    m.m[0] = 2.0f / (r - l);
    m.m[5] = 2.0f / (t - b);
    m.m[10] = -2.0f / (zfar - znear);
    m.m[12] = -(r + l) / (r - l);
    m.m[13] = -(t + b) / (t - b);
    m.m[14] = -(zfar + znear) / (zfar - znear);
    return m;
}

Mat4 mat4_look_at(Vec3 eye, Vec3 center, Vec3 up)
{
    Mat4 r = mat4_identity();
    Vec3 f = vec3_norm(vec3_sub(center, eye));
    Vec3 s = vec3_norm(vec3_cross(f, up));
    Vec3 u = vec3_cross(s, f);

    r.m[0] = s.x;
    r.m[4] = s.y;
    r.m[8] = s.z;
    r.m[1] = u.x;
    r.m[5] = u.y;
    r.m[9] = u.z;
    r.m[2] = -f.x;
    r.m[6] = -f.y;
    r.m[10] = -f.z;
    r.m[12] = -vec3_dot(s, eye);
    r.m[13] = -vec3_dot(u, eye);
    r.m[14] = vec3_dot(f, eye);
    return r;
}

Mat4 mat4_translate(float x, float y, float z)
{
    Mat4 r = mat4_identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

Mat4 mat4_camera_rot(float yaw_deg, float pitch_deg)
{
    float yaw = yaw_deg * MC_PI / 180.0f;
    float pitch = pitch_deg * MC_PI / 180.0f;
    float cy = cosf(yaw);
    float sy = sinf(yaw);
    float cp = cosf(pitch);
    float sp = sinf(pitch);
    Mat4 r = mat4_identity();

    /* rotation = Rx(pitch) * Ry(yaw), forward is -Z before rotation */
    r.m[0] = cy;
    r.m[1] = 0.0f;
    r.m[2] = -sy;
    r.m[4] = sp * sy;
    r.m[5] = cp;
    r.m[6] = sp * cy;
    r.m[8] = cp * sy;
    r.m[9] = -sp;
    r.m[10] = cp * cy;
    return r;
}

bool gfx3d_project(Mat4 view, Mat4 proj, Vec3 p, float *sx, float *sy)
{
    /* clip = proj * view * (p,1); both matrices are column-major */
    float vx = view.m[0] * p.x + view.m[4] * p.y + view.m[8] * p.z + view.m[12];
    float vy = view.m[1] * p.x + view.m[5] * p.y + view.m[9] * p.z + view.m[13];
    float vz = view.m[2] * p.x + view.m[6] * p.y + view.m[10] * p.z + view.m[14];
    float vw = view.m[3] * p.x + view.m[7] * p.y + view.m[11] * p.z + view.m[15];
    float cx = proj.m[0] * vx + proj.m[4] * vy + proj.m[8] * vz + proj.m[12] * vw;
    float cy = proj.m[1] * vx + proj.m[5] * vy + proj.m[9] * vz + proj.m[13] * vw;
    float cw = proj.m[3] * vx + proj.m[7] * vy + proj.m[11] * vz + proj.m[15] * vw;
    if (cw <= 0.0001f) {
        return false;
    }
    *sx = (cx / cw * 0.5f + 0.5f) * (float)ui_w();
    *sy = (0.5f - cy / cw * 0.5f) * (float)ui_h();
    return true;
}
