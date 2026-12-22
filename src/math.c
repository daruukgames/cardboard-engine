/*
 * Cardboard Engine - matrices, quaternions, cameras and frustum culling.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

ce_mat4 ce_mat4_identity(void)
{
    ce_mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

ce_mat4 ce_mat4_multiply(ce_mat4 a, ce_mat4 b)
{
    ce_mat4 r;
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a.m[k * 4 + row] * b.m[column * 4 + k];
            r.m[column * 4 + row] = sum;
        }
    }
    return r;
}

ce_mat4 ce_mat4_translate(ce_v3 translation)
{
    ce_mat4 r = ce_mat4_identity();
    r.m[12] = translation.x;
    r.m[13] = translation.y;
    r.m[14] = translation.z;
    return r;
}

ce_mat4 ce_mat4_scale(ce_v3 scale)
{
    ce_mat4 r = ce_mat4_identity();
    r.m[0] = scale.x;
    r.m[5] = scale.y;
    r.m[10] = scale.z;
    return r;
}

ce_mat4 ce_mat4_rotate_x(float radians)
{
    float c = cosf(radians);
    float s = sinf(radians);
    ce_mat4 r = ce_mat4_identity();
    r.m[5] = c;  r.m[6] = s;
    r.m[9] = -s; r.m[10] = c;
    return r;
}

ce_mat4 ce_mat4_rotate_y(float radians)
{
    float c = cosf(radians);
    float s = sinf(radians);
    ce_mat4 r = ce_mat4_identity();
    r.m[0] = c;  r.m[2] = -s;
    r.m[8] = s;  r.m[10] = c;
    return r;
}

ce_mat4 ce_mat4_rotate_z(float radians)
{
    float c = cosf(radians);
    float s = sinf(radians);
    ce_mat4 r = ce_mat4_identity();
    r.m[0] = c; r.m[1] = s;
    r.m[4] = -s; r.m[5] = c;
    return r;
}

ce_mat4 ce_mat4_perspective(float fov_y_radians, float aspect, float near_z, float far_z)
{
    float tan_half = tanf(fov_y_radians * 0.5f);
    ce_mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = 1.0f / (tan_half * aspect);
    r.m[5] = 1.0f / tan_half;
    r.m[10] = -(far_z + near_z) / (far_z - near_z);
    r.m[11] = -1.0f;
    r.m[14] = -(2.0f * far_z * near_z) / (far_z - near_z);
    return r;
}

ce_mat4 ce_mat4_ortho(float left, float right, float bottom, float top,
                      float near_z, float far_z)
{
    ce_mat4 r = ce_mat4_identity();
    r.m[0] = 2.0f / (right - left);
    r.m[5] = 2.0f / (top - bottom);
    r.m[10] = -2.0f / (far_z - near_z);
    r.m[12] = -(right + left) / (right - left);
    r.m[13] = -(top + bottom) / (top - bottom);
    r.m[14] = -(far_z + near_z) / (far_z - near_z);
    return r;
}

ce_mat4 ce_mat4_look_at(ce_v3 eye, ce_v3 center, ce_v3 up)
{
    ce_v3 f = ce_v3_normalize(ce_v3_sub(center, eye));
    ce_v3 s = ce_v3_normalize(ce_v3_cross(f, up));
    ce_v3 u = ce_v3_cross(s, f);

    ce_mat4 r = ce_mat4_identity();
    r.m[0] = s.x;
    r.m[4] = s.y;
    r.m[8] = s.z;
    r.m[1] = u.x;
    r.m[5] = u.y;
    r.m[9] = u.z;
    r.m[2] = -f.x;
    r.m[6] = -f.y;
    r.m[10] = -f.z;
    r.m[12] = -ce_v3_dot(s, eye);
    r.m[13] = -ce_v3_dot(u, eye);
    r.m[14] = ce_v3_dot(f, eye);
    return r;
}

ce_mat4 ce_mat4_inverse(ce_mat4 mat)
{
    const float *m = mat.m;
    float inv[16];

    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] -
             m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
             m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] +
             m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
             m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] -
             m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
             m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] +
              m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
              m[12] * m[5] * m[10] + m[12] * m[6] * m[9];

    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] +
             m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
             m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] -
             m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
             m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] +
             m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
             m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] -
              m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
              m[12] * m[1] * m[10] - m[12] * m[2] * m[9];

    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] -
             m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
             m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] +
             m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
             m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] -
              m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
              m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] +
              m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
              m[12] * m[1] * m[6] + m[12] * m[2] * m[5];

    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] +
             m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
             m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] -
             m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
             m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] +
              m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
              m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] -
              m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
              m[8] * m[1] * m[6] - m[8] * m[2] * m[5];

    float determinant = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    ce_mat4 result = ce_mat4_identity();
    if (fabsf(determinant) < 1e-12f)
        return result;

    float inv_det = 1.0f / determinant;
    for (int i = 0; i < 16; ++i)
        result.m[i] = inv[i] * inv_det;
    return result;
}

ce_mat4 ce_mat4_transpose(ce_mat4 mat)
{
    ce_mat4 r;
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row)
            r.m[column * 4 + row] = mat.m[row * 4 + column];
    return r;
}

ce_v4 ce_mat4_mul_v4(ce_mat4 mat, ce_v4 v)
{
    ce_v4 r;
    r.x = mat.m[0] * v.x + mat.m[4] * v.y + mat.m[8] * v.z + mat.m[12] * v.w;
    r.y = mat.m[1] * v.x + mat.m[5] * v.y + mat.m[9] * v.z + mat.m[13] * v.w;
    r.z = mat.m[2] * v.x + mat.m[6] * v.y + mat.m[10] * v.z + mat.m[14] * v.w;
    r.w = mat.m[3] * v.x + mat.m[7] * v.y + mat.m[11] * v.z + mat.m[15] * v.w;
    return r;
}

ce_v3 ce_mat4_point(ce_mat4 mat, ce_v3 p)
{
    ce_v4 result = ce_mat4_mul_v4(mat, ce_v4_make(p.x, p.y, p.z, 1.0f));
    if (fabsf(result.w) > 1e-8f) {
        result.x /= result.w;
        result.y /= result.w;
        result.z /= result.w;
    }
    return ce_v3_make(result.x, result.y, result.z);
}

ce_v3 ce_mat4_direction(ce_mat4 mat, ce_v3 d)
{
    ce_v4 result = ce_mat4_mul_v4(mat, ce_v4_make(d.x, d.y, d.z, 0.0f));
    return ce_v3_make(result.x, result.y, result.z);
}

ce_quat ce_quat_identity(void)
{
    ce_quat q = {0.0f, 0.0f, 0.0f, 1.0f};
    return q;
}

ce_quat ce_quat_from_axis_angle(ce_v3 axis, float radians)
{
    ce_v3 n = ce_v3_normalize(axis);
    float half = radians * 0.5f;
    float s = sinf(half);
    ce_quat q;
    q.x = n.x * s;
    q.y = n.y * s;
    q.z = n.z * s;
    q.w = cosf(half);
    return q;
}

ce_quat ce_quat_multiply(ce_quat a, ce_quat b)
{
    ce_quat q;
    q.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    q.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    q.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    q.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return q;
}

ce_quat ce_quat_normalize(ce_quat q)
{
    float length = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (length < 1e-8f)
        return ce_quat_identity();
    float inv = 1.0f / length;
    q.x *= inv;
    q.y *= inv;
    q.z *= inv;
    q.w *= inv;
    return q;
}

/* Yaw around Y, pitch around X, roll around Z: R = Ry * Rx * Rz. */
ce_quat ce_quat_from_euler_degrees(float yaw, float pitch, float roll)
{
    ce_quat qy = ce_quat_from_axis_angle(ce_v3_make(0, 1, 0), yaw * CE_DEG_TO_RAD);
    ce_quat qx = ce_quat_from_axis_angle(ce_v3_make(1, 0, 0), pitch * CE_DEG_TO_RAD);
    ce_quat qz = ce_quat_from_axis_angle(ce_v3_make(0, 0, 1), roll * CE_DEG_TO_RAD);
    return ce_quat_normalize(ce_quat_multiply(ce_quat_multiply(qy, qx), qz));
}

ce_mat4 ce_quat_to_mat4(ce_quat q)
{
    q = ce_quat_normalize(q);
    float x = q.x, y = q.y, z = q.z, w = q.w;
    float xx = x * x, yy = y * y, zz = z * z;
    float xy = x * y, xz = x * z, yz = y * z;
    float wx = w * x, wy = w * y, wz = w * z;

    ce_mat4 r = ce_mat4_identity();
    r.m[0] = 1.0f - 2.0f * (yy + zz);
    r.m[1] = 2.0f * (xy + wz);
    r.m[2] = 2.0f * (xz - wy);

    r.m[4] = 2.0f * (xy - wz);
    r.m[5] = 1.0f - 2.0f * (xx + zz);
    r.m[6] = 2.0f * (yz + wx);

    r.m[8] = 2.0f * (xz + wy);
    r.m[9] = 2.0f * (yz - wx);
    r.m[10] = 1.0f - 2.0f * (xx + yy);
    return r;
}

ce_v3 ce_quat_rotate(ce_quat q, ce_v3 v)
{
    /* v' = v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v) */
    ce_v3 u = ce_v3_make(q.x, q.y, q.z);
    ce_v3 t = ce_v3_add(ce_v3_cross(u, v), ce_v3_scale(v, q.w));
    return ce_v3_add(v, ce_v3_scale(ce_v3_cross(u, t), 2.0f));
}

/* --- frustum ------------------------------------------------------------- */

ce_frustum ce_frustum_from_view_projection(ce_mat4 vp)
{
    const float *m = vp.m;
    ce_frustum f;

    /* Each plane is a row combination: left = row3 + row0, right = row3 - row0,
     * bottom = row3 + row1, top = row3 - row1, near = row3 + row2,
     * far = row3 - row2. Rows are gathered from the column-major layout. */
    const float r0[4] = {m[0], m[4], m[8], m[12]};
    const float r1[4] = {m[1], m[5], m[9], m[13]};
    const float r2[4] = {m[2], m[6], m[10], m[14]};
    const float r3[4] = {m[3], m[7], m[11], m[15]};

    float planes[6][4] = {
        {r3[0] + r0[0], r3[1] + r0[1], r3[2] + r0[2], r3[3] + r0[3]},
        {r3[0] - r0[0], r3[1] - r0[1], r3[2] - r0[2], r3[3] - r0[3]},
        {r3[0] + r1[0], r3[1] + r1[1], r3[2] + r1[2], r3[3] + r1[3]},
        {r3[0] - r1[0], r3[1] - r1[1], r3[2] - r1[2], r3[3] - r1[3]},
        {r3[0] + r2[0], r3[1] + r2[1], r3[2] + r2[2], r3[3] + r2[3]},
        {r3[0] - r2[0], r3[1] - r2[1], r3[2] - r2[2], r3[3] - r2[3]},
    };

    for (int i = 0; i < 6; ++i) {
        float length = sqrtf(planes[i][0] * planes[i][0] + planes[i][1] * planes[i][1] +
                             planes[i][2] * planes[i][2]);
        float inv = length > 1e-8f ? 1.0f / length : 0.0f;
        f.planes[i] = ce_v4_make(planes[i][0] * inv, planes[i][1] * inv,
                                 planes[i][2] * inv, planes[i][3] * inv);
    }
    return f;
}

bool ce_frustum_intersects_sphere(const ce_frustum *frustum, ce_v3 center, float radius)
{
    for (int i = 0; i < 6; ++i) {
        ce_v4 plane = frustum->planes[i];
        float distance = plane.x * center.x + plane.y * center.y + plane.z * center.z + plane.w;
        if (distance < -radius)
            return false;
    }
    return true;
}

bool ce_frustum_intersects_aabb(const ce_frustum *frustum, ce_aabb box)
{
    /* Test the AABB's positive vertex against each plane. */
    for (int i = 0; i < 6; ++i) {
        ce_v4 plane = frustum->planes[i];
        ce_v3 positive = ce_v3_make(plane.x >= 0.0f ? box.max.x : box.min.x,
                                    plane.y >= 0.0f ? box.max.y : box.min.y,
                                    plane.z >= 0.0f ? box.max.z : box.min.z);
        if (plane.x * positive.x + plane.y * positive.y + plane.z * positive.z + plane.w < 0.0f)
            return false;
    }
    return true;
}

/* --- AABB, spheres and rays ---------------------------------------------- */

ce_aabb ce_aabb_from_center_size(ce_v3 center, ce_v3 size)
{
    ce_v3 half = ce_v3_scale(ce_v3_make(fabsf(size.x), fabsf(size.y), fabsf(size.z)), 0.5f);
    ce_aabb box = {ce_v3_sub(center, half), ce_v3_add(center, half)};
    return box;
}

ce_aabb ce_aabb_union(ce_aabb a, ce_aabb b)
{
    ce_aabb out;
    out.min = ce_v3_make(ce_minf(a.min.x, b.min.x), ce_minf(a.min.y, b.min.y),
                         ce_minf(a.min.z, b.min.z));
    out.max = ce_v3_make(ce_maxf(a.max.x, b.max.x), ce_maxf(a.max.y, b.max.y),
                         ce_maxf(a.max.z, b.max.z));
    return out;
}

ce_aabb ce_aabb_expand(ce_aabb box, float amount)
{
    box.min = ce_v3_sub(box.min, ce_v3_make(amount, amount, amount));
    box.max = ce_v3_add(box.max, ce_v3_make(amount, amount, amount));
    return box;
}

bool ce_aabb_contains_point(ce_aabb box, ce_v3 point)
{
    return point.x >= box.min.x && point.x <= box.max.x &&
           point.y >= box.min.y && point.y <= box.max.y &&
           point.z >= box.min.z && point.z <= box.max.z;
}

bool ce_aabb_intersects(ce_aabb a, ce_aabb b)
{
    return a.min.x <= b.max.x && a.max.x >= b.min.x &&
           a.min.y <= b.max.y && a.max.y >= b.min.y &&
           a.min.z <= b.max.z && a.max.z >= b.min.z;
}

bool ce_aabb_intersects_sphere(ce_aabb box, ce_v3 center, float radius)
{
    if (radius < 0.0f)
        return false;
    float x = ce_clampf(center.x, box.min.x, box.max.x);
    float y = ce_clampf(center.y, box.min.y, box.max.y);
    float z = ce_clampf(center.z, box.min.z, box.max.z);
    float dx = center.x - x, dy = center.y - y, dz = center.z - z;
    return dx * dx + dy * dy + dz * dz <= radius * radius;
}

ce_aabb ce_aabb_transform(ce_aabb box, ce_mat4 transform)
{
    ce_v3 min = ce_v3_make(0, 0, 0);
    ce_v3 max = ce_v3_make(0, 0, 0);
    for (int corner = 0; corner < 8; ++corner) {
        ce_v3 point = ce_v3_make((corner & 1) ? box.max.x : box.min.x,
                                 (corner & 2) ? box.max.y : box.min.y,
                                 (corner & 4) ? box.max.z : box.min.z);
        ce_v3 world = ce_mat4_point(transform, point);
        if (corner == 0) {
            min = world;
            max = world;
        } else {
            min = ce_v3_make(ce_minf(min.x, world.x), ce_minf(min.y, world.y),
                             ce_minf(min.z, world.z));
            max = ce_v3_make(ce_maxf(max.x, world.x), ce_maxf(max.y, world.y),
                             ce_maxf(max.z, world.z));
        }
    }
    ce_aabb out = {min, max};
    return out;
}

bool ce_spheres_intersect(ce_v3 center_a, float radius_a, ce_v3 center_b, float radius_b)
{
    if (radius_a < 0.0f || radius_b < 0.0f)
        return false;
    float radius = radius_a + radius_b;
    return ce_v3_length_sq(ce_v3_sub(center_a, center_b)) <= radius * radius;
}

bool ce_sphere_contact_aabb(ce_v3 center, float radius, ce_aabb box, ce_v3 *normal_out,
                            float *depth_out)
{
    if (normal_out != NULL)
        *normal_out = ce_v3_make(0, 0, 0);
    if (depth_out != NULL)
        *depth_out = 0.0f;
    if (radius <= 0.0f)
        return false;

    ce_v3 closest = ce_v3_make(ce_clampf(center.x, box.min.x, box.max.x),
                               ce_clampf(center.y, box.min.y, box.max.y),
                               ce_clampf(center.z, box.min.z, box.max.z));
    ce_v3 delta = ce_v3_sub(center, closest);
    float distance_sq = ce_v3_length_sq(delta);
    if (distance_sq > radius * radius)
        return false;

    if (distance_sq > 1e-12f) {
        float distance = sqrtf(distance_sq);
        if (normal_out != NULL)
            *normal_out = ce_v3_scale(delta, 1.0f / distance);
        if (depth_out != NULL)
            *depth_out = radius - distance;
        return true;
    }

    /* The centre is inside the box: exit through the nearest face. */
    float distances[6] = {
        center.x - box.min.x, box.max.x - center.x,
        center.y - box.min.y, box.max.y - center.y,
        center.z - box.min.z, box.max.z - center.z,
    };
    int best = 0;
    for (int i = 1; i < 6; ++i) {
        if (distances[i] < distances[best])
            best = i;
    }
    ce_v3 normal = ce_v3_make(0, 0, 0);
    if (best == 0) normal.x = -1.0f;
    else if (best == 1) normal.x = 1.0f;
    else if (best == 2) normal.y = -1.0f;
    else if (best == 3) normal.y = 1.0f;
    else if (best == 4) normal.z = -1.0f;
    else normal.z = 1.0f;
    if (normal_out != NULL)
        *normal_out = normal;
    if (depth_out != NULL)
        *depth_out = radius + distances[best];
    return true;
}

static bool safe_direction(ce_v3 direction, ce_v3 *out)
{
    float length = ce_v3_length(direction);
    if (length <= 1e-9f || !isfinite(length))
        return false;
    *out = ce_v3_scale(direction, 1.0f / length);
    return true;
}

bool ce_ray_intersect_aabb(ce_v3 origin, ce_v3 direction, ce_aabb box,
                           float max_distance, float *distance_out, ce_v3 *normal_out)
{
    if (distance_out != NULL)
        *distance_out = 0.0f;
    if (normal_out != NULL)
        *normal_out = ce_v3_make(0, 0, 0);
    if (max_distance < 0.0f)
        return false;
    ce_v3 d;
    if (!safe_direction(direction, &d))
        return false;

    float t_enter = -INFINITY;
    float t_exit = INFINITY;
    int enter_axis = -1;
    float enter_sign = 0.0f;
    const float o[3] = {origin.x, origin.y, origin.z};
    const float dir[3] = {d.x, d.y, d.z};
    const float lo[3] = {box.min.x, box.min.y, box.min.z};
    const float hi[3] = {box.max.x, box.max.y, box.max.z};

    for (int axis = 0; axis < 3; ++axis) {
        if (fabsf(dir[axis]) < 1e-9f) {
            if (o[axis] < lo[axis] || o[axis] > hi[axis])
                return false;
            continue;
        }
        float inverse = 1.0f / dir[axis];
        float t0 = (lo[axis] - o[axis]) * inverse;
        float t1 = (hi[axis] - o[axis]) * inverse;
        float sign = -1.0f;
        if (t0 > t1) {
            float swap = t0;
            t0 = t1;
            t1 = swap;
            sign = 1.0f;
        }
        if (t0 > t_enter) {
            t_enter = t0;
            enter_axis = axis;
            enter_sign = sign;
        }
        if (t1 < t_exit)
            t_exit = t1;
        if (t_enter > t_exit)
            return false;
    }

    float t = t_enter > 0.0f ? t_enter : 0.0f;
    if (t_exit < 0.0f || t > max_distance)
        return false;
    if (distance_out != NULL)
        *distance_out = t;
    if (normal_out != NULL && t_enter > 0.0f && enter_axis >= 0) {
        ce_v3 normal = ce_v3_make(0, 0, 0);
        if (enter_axis == 0) normal.x = enter_sign;
        else if (enter_axis == 1) normal.y = enter_sign;
        else normal.z = enter_sign;
        *normal_out = normal;
    }
    return true;
}

bool ce_ray_intersect_sphere(ce_v3 origin, ce_v3 direction, ce_v3 center, float radius,
                             float max_distance, float *distance_out, ce_v3 *normal_out)
{
    if (distance_out != NULL)
        *distance_out = 0.0f;
    if (normal_out != NULL)
        *normal_out = ce_v3_make(0, 0, 0);
    if (radius < 0.0f || max_distance < 0.0f)
        return false;
    ce_v3 d;
    if (!safe_direction(direction, &d))
        return false;

    ce_v3 oc = ce_v3_sub(origin, center);
    float c = ce_v3_length_sq(oc) - radius * radius;
    if (c <= 0.0f) {
        if (normal_out != NULL)
            *normal_out = ce_v3_neg(d);
        return true;
    }
    float b = ce_v3_dot(oc, d);
    float discriminant = b * b - c;
    if (discriminant < 0.0f)
        return false;
    float t = -b - sqrtf(discriminant);
    if (t < 0.0f)
        t = -b + sqrtf(discriminant);
    if (t < 0.0f || t > max_distance)
        return false;
    if (distance_out != NULL)
        *distance_out = t;
    if (normal_out != NULL) {
        ce_v3 hit = ce_v3_add(origin, ce_v3_scale(d, t));
        *normal_out = ce_v3_normalize(ce_v3_sub(hit, center));
    }
    return true;
}

bool ce_ray_intersect_plane(ce_v3 origin, ce_v3 direction, ce_v3 plane_point,
                            ce_v3 plane_normal, float max_distance, float *distance_out)
{
    if (distance_out != NULL)
        *distance_out = 0.0f;
    if (max_distance < 0.0f)
        return false;
    ce_v3 d;
    if (!safe_direction(direction, &d))
        return false;
    float normal_length = ce_v3_length(plane_normal);
    if (normal_length <= 1e-9f)
        return false;
    ce_v3 normal = ce_v3_scale(plane_normal, 1.0f / normal_length);
    float denominator = ce_v3_dot(d, normal);
    if (fabsf(denominator) < 1e-8f)
        return false;
    float t = ce_v3_dot(ce_v3_sub(plane_point, origin), normal) / denominator;
    if (t < 0.0f || t > max_distance)
        return false;
    if (distance_out != NULL)
        *distance_out = t;
    return true;
}

bool ce_mesh_raycast(const ce_mesh *mesh, ce_mat4 model, ce_v3 origin, ce_v3 direction,
                     float max_distance, float *distance_out, ce_v3 *normal_out)
{
    if (distance_out != NULL)
        *distance_out = 0.0f;
    if (normal_out != NULL)
        *normal_out = ce_v3_make(0, 0, 0);
    if (mesh == NULL || mesh->cpu_vertices == NULL || mesh->cpu_indices == NULL ||
        mesh->cpu_index_count < 3 || max_distance < 0.0f)
        return false;
    ce_v3 d;
    if (!safe_direction(direction, &d))
        return false;

    ce_mat4 inverse = ce_mat4_inverse(model);
    ce_v3 local_origin = ce_mat4_point(inverse, origin);
    ce_v3 local_raw = ce_mat4_direction(inverse, d);
    float raw_length = ce_v3_length(local_raw);
    if (raw_length <= 1e-12f)
        return false;
    ce_v3 local_direction = ce_v3_scale(local_raw, 1.0f / raw_length);
    float local_max = max_distance * raw_length;

    ce_mat4 normal_matrix = ce_mat4_transpose(inverse);
    bool found = false;
    float best_local_t = local_max;
    ce_v3 best_local_normal = ce_v3_make(0, 1, 0);

    for (int i = 0; i + 2 < mesh->cpu_index_count; i += 3) {
        uint32_t ia = mesh->cpu_indices[i];
        uint32_t ib = mesh->cpu_indices[i + 1];
        uint32_t ic = mesh->cpu_indices[i + 2];
        if (ia >= (uint32_t)mesh->vertex_count || ib >= (uint32_t)mesh->vertex_count ||
            ic >= (uint32_t)mesh->vertex_count)
            continue;
        ce_v3 a = mesh->cpu_vertices[ia].position;
        ce_v3 b = mesh->cpu_vertices[ib].position;
        ce_v3 c = mesh->cpu_vertices[ic].position;
        ce_v3 e1 = ce_v3_sub(b, a);
        ce_v3 e2 = ce_v3_sub(c, a);
        ce_v3 p = ce_v3_cross(local_direction, e2);
        float determinant = ce_v3_dot(e1, p);
        if (fabsf(determinant) < 1e-10f)
            continue;
        float inverse_det = 1.0f / determinant;
        ce_v3 tvec = ce_v3_sub(local_origin, a);
        float u = ce_v3_dot(tvec, p) * inverse_det;
        if (u < -1e-6f || u > 1.0f + 1e-6f)
            continue;
        ce_v3 q = ce_v3_cross(tvec, e1);
        float v = ce_v3_dot(local_direction, q) * inverse_det;
        if (v < -1e-6f || u + v > 1.0f + 1e-6f)
            continue;
        float t = ce_v3_dot(e2, q) * inverse_det;
        if (t < 0.0f || t > best_local_t)
            continue;
        ce_v3 normal = ce_v3_cross(e1, e2);
        if (ce_v3_dot(normal, local_direction) > 0.0f)
            normal = ce_v3_neg(normal);
        best_local_t = t;
        best_local_normal = normal;
        found = true;
    }
    if (!found)
        return false;

    if (distance_out != NULL)
        *distance_out = best_local_t / raw_length;
    if (normal_out != NULL) {
        ce_v3 world_normal = ce_mat4_direction(normal_matrix, best_local_normal);
        ce_v3 normalized = ce_v3_normalize(world_normal);
        if (ce_v3_length_sq(normalized) < 0.5f)
            normalized = ce_v3_neg(d);
        else if (ce_v3_dot(normalized, d) > 0.0f)
            normalized = ce_v3_neg(normalized);
        *normal_out = normalized;
    }
    return true;
}

/* --- camera -------------------------------------------------------------- */

ce_camera ce_camera_create(ce_v3 position, ce_v3 target, float aspect)
{
    ce_camera camera;
    memset(&camera, 0, sizeof(camera));
    camera.position = position;
    camera.target = target;
    camera.up = ce_v3_make(0.0f, 1.0f, 0.0f);
    camera.fov_y_degrees = 50.0f;
    camera.near_z = 0.05f;
    camera.far_z = 300.0f;
    camera.aspect = aspect > 0.01f ? aspect : 16.0f / 9.0f;
    return camera;
}

ce_mat4 ce_camera_view(const ce_camera *camera)
{
    return ce_mat4_look_at(camera->position, camera->target, camera->up);
}

ce_mat4 ce_camera_projection(const ce_camera *camera)
{
    return ce_mat4_perspective(camera->fov_y_degrees * CE_DEG_TO_RAD, camera->aspect,
                               camera->near_z, camera->far_z);
}

ce_mat4 ce_camera_view_projection(const ce_camera *camera)
{
    return ce_mat4_multiply(ce_camera_projection(camera), ce_camera_view(camera));
}

ce_v3 ce_camera_ray_direction(const ce_camera *camera, float ndc_x, float ndc_y)
{
    ce_mat4 inverse_vp = ce_mat4_inverse(ce_camera_view_projection(camera));
    ce_v4 near_point = ce_mat4_mul_v4(inverse_vp, ce_v4_make(ndc_x, ndc_y, -1.0f, 1.0f));
    ce_v4 far_point = ce_mat4_mul_v4(inverse_vp, ce_v4_make(ndc_x, ndc_y, 1.0f, 1.0f));
    ce_v3 near_world = ce_v3_make(near_point.x / near_point.w, near_point.y / near_point.w,
                                  near_point.z / near_point.w);
    ce_v3 far_world = ce_v3_make(far_point.x / far_point.w, far_point.y / far_point.w,
                                 far_point.z / far_point.w);
    return ce_v3_normalize(ce_v3_sub(far_world, near_world));
}

void ce_camera_look_at(ce_camera *camera, ce_v3 position, ce_v3 target, ce_v3 up)
{
    if (camera == NULL)
        return;
    camera->position = position;
    camera->target = target;
    if (ce_v3_length_sq(up) > 1e-10f)
        camera->up = ce_v3_normalize(up);
}

bool ce_camera_project(const ce_camera *camera, ce_v3 world, float *ndc_x, float *ndc_y,
                       float *depth)
{
    if (camera == NULL)
        return false;
    ce_v4 clip = ce_mat4_mul_v4(ce_camera_view_projection(camera),
                                ce_v4_make(world.x, world.y, world.z, 1.0f));
    if (clip.w <= 1e-9f)
        return false;
    if (ndc_x != NULL)
        *ndc_x = clip.x / clip.w;
    if (ndc_y != NULL)
        *ndc_y = clip.y / clip.w;
    if (depth != NULL)
        *depth = clip.z / clip.w;
    return true;
}

ce_v3 ce_camera_unproject(const ce_camera *camera, float ndc_x, float ndc_y, float depth)
{
    if (camera == NULL)
        return ce_v3_make(0, 0, 0);
    ce_mat4 inverse = ce_mat4_inverse(ce_camera_view_projection(camera));
    ce_v4 point = ce_mat4_mul_v4(inverse, ce_v4_make(ndc_x, ndc_y, depth, 1.0f));
    if (fabsf(point.w) <= 1e-9f)
        return ce_v3_make(0, 0, 0);
    return ce_v3_make(point.x / point.w, point.y / point.w, point.z / point.w);
}

bool ce_camera_screen_ray(const ce_camera *camera, float pixel_x, float pixel_y,
                          float viewport_width, float viewport_height, ce_v3 *origin,
                          ce_v3 *direction)
{
    if (camera == NULL || viewport_width <= 0.0f || viewport_height <= 0.0f)
        return false;
    float ndc_x = (pixel_x / viewport_width) * 2.0f - 1.0f;
    float ndc_y = 1.0f - (pixel_y / viewport_height) * 2.0f;
    ce_v3 ray = ce_camera_ray_direction(camera, ndc_x, ndc_y);
    if (origin != NULL)
        *origin = camera->position;
    if (direction != NULL)
        *direction = ray;
    return ce_v3_length_sq(ray) > 0.5f;
}

/* --- orbit camera -------------------------------------------------------- */

void ce_orbit_camera_init(ce_orbit_camera *orbit, ce_v3 target, float distance)
{
    memset(orbit, 0, sizeof(*orbit));
    orbit->target = target;
    orbit->yaw_degrees = 38.0f;
    orbit->pitch_degrees = 18.0f;
    orbit->distance = distance;
    orbit->min_distance = 3.0f;
    orbit->max_distance = 60.0f;
    orbit->auto_orbit_speed = 2.2f;
    orbit->idle_time = 0.0f;
    orbit->mouse_sensitivity = 0.22f;
    orbit->stick_sensitivity = 90.0f;
}

void ce_orbit_camera_update(ce_orbit_camera *orbit, ce_camera *camera,
                            const ce_input *input, float dt, bool input_enabled)
{
    bool interacted = false;
    float yaw_input = 0.0f;
    float pitch_input = 0.0f;

    if (input_enabled) {
        if (input->mouse_down[CE_MOUSE_LEFT] || input->mouse_down[CE_MOUSE_RIGHT]) {
            yaw_input += input->mouse_dx * orbit->mouse_sensitivity;
            pitch_input += input->mouse_dy * orbit->mouse_sensitivity;
            interacted = input->mouse_dx != 0.0f || input->mouse_dy != 0.0f;
        }
        if (input->pad_connected) {
            float deadzone = 0.18f;
            float rx = fabsf(input->pad_right_stick.x) > deadzone ? input->pad_right_stick.x : 0.0f;
            float ry = fabsf(input->pad_right_stick.y) > deadzone ? input->pad_right_stick.y : 0.0f;
            yaw_input += rx * orbit->stick_sensitivity * dt;
            pitch_input -= ry * orbit->stick_sensitivity * dt;
            interacted = interacted || rx != 0.0f || ry != 0.0f;

            float lx = fabsf(input->pad_left_stick.x) > deadzone ? input->pad_left_stick.x : 0.0f;
            float ly = fabsf(input->pad_left_stick.y) > deadzone ? input->pad_left_stick.y : 0.0f;
            if (lx != 0.0f || ly != 0.0f) {
                float speed = orbit->distance * 0.55f;
                ce_v3 right = ce_v3_make(cosf(orbit->yaw_degrees * CE_DEG_TO_RAD), 0.0f,
                                         -sinf(orbit->yaw_degrees * CE_DEG_TO_RAD));
                ce_v3 forward = ce_v3_make(right.z, 0.0f, -right.x);
                orbit->target = ce_v3_add(orbit->target, ce_v3_scale(right, lx * speed * dt));
                orbit->target = ce_v3_add(orbit->target, ce_v3_scale(forward, ly * speed * dt));
                interacted = true;
            }
            orbit->distance -= (input->pad_r2 - input->pad_l2) * orbit->distance * 1.6f * dt;
        }
    }

    if (input_enabled && input->scroll != 0.0f) {
        orbit->distance -= input->scroll * orbit->distance * 0.12f;
        interacted = true;
    }

    if (input_enabled && (input->key_down[CE_KEY_A] || input->key_down[CE_KEY_D] ||
                          input->key_down[CE_KEY_W] || input->key_down[CE_KEY_S] ||
                          input->key_down[CE_KEY_Q] || input->key_down[CE_KEY_E])) {
        float speed = orbit->distance * (input->key_down[CE_KEY_LEFT_SHIFT] ? 1.4f : 0.7f);
        ce_v3 right = ce_v3_make(cosf(orbit->yaw_degrees * CE_DEG_TO_RAD), 0.0f,
                                 -sinf(orbit->yaw_degrees * CE_DEG_TO_RAD));
        ce_v3 forward = ce_v3_make(right.z, 0.0f, -right.x);
        if (input->key_down[CE_KEY_A])
            orbit->target = ce_v3_add(orbit->target, ce_v3_scale(right, -speed * dt));
        if (input->key_down[CE_KEY_D])
            orbit->target = ce_v3_add(orbit->target, ce_v3_scale(right, speed * dt));
        if (input->key_down[CE_KEY_W])
            orbit->target = ce_v3_add(orbit->target, ce_v3_scale(forward, speed * dt));
        if (input->key_down[CE_KEY_S])
            orbit->target = ce_v3_add(orbit->target, ce_v3_scale(forward, -speed * dt));
        if (input->key_down[CE_KEY_Q])
            orbit->target.y -= speed * dt;
        if (input->key_down[CE_KEY_E])
            orbit->target.y += speed * dt;
        interacted = true;
    }

    if (!interacted && input_enabled) {
        orbit->idle_time += dt;
        if (orbit->idle_time > 2.5f)
            orbit->yaw_degrees += orbit->auto_orbit_speed * dt;
    } else if (interacted) {
        orbit->idle_time = 0.0f;
    }

    orbit->yaw_degrees += yaw_input;
    orbit->pitch_degrees = ce_clampf(orbit->pitch_degrees + pitch_input, -8.0f, 82.0f);
    orbit->distance = ce_clampf(orbit->distance, orbit->min_distance, orbit->max_distance);

    float yaw = orbit->yaw_degrees * CE_DEG_TO_RAD;
    float pitch = orbit->pitch_degrees * CE_DEG_TO_RAD;
    float horizontal = orbit->distance * cosf(pitch);
    ce_v3 offset = ce_v3_make(sinf(yaw) * horizontal,
                              sinf(pitch) * orbit->distance,
                              cosf(yaw) * horizontal);
    camera->target = orbit->target;
    camera->position = ce_v3_add(orbit->target, offset);
    camera->up = ce_v3_make(0.0f, 1.0f, 0.0f);
}

/* --- fly camera ---------------------------------------------------------- */

void ce_fly_camera_init(ce_fly_camera *fly, ce_v3 position, float yaw_degrees,
                        float pitch_degrees)
{
    if (fly == NULL)
        return;
    memset(fly, 0, sizeof(*fly));
    fly->position = position;
    fly->yaw_degrees = yaw_degrees;
    fly->pitch_degrees = ce_clampf(pitch_degrees, -89.0f, 89.0f);
    fly->move_speed = 6.0f;
    fly->boost_multiplier = 3.0f;
    fly->mouse_sensitivity = 0.12f;
    fly->turn_speed = 110.0f;
    fly->stick_sensitivity = 130.0f;
    fly->fov_y_degrees = 60.0f;
}

static ce_v3 fly_forward(float yaw_degrees, float pitch_degrees)
{
    float yaw = yaw_degrees * CE_DEG_TO_RAD;
    float pitch = pitch_degrees * CE_DEG_TO_RAD;
    return ce_v3_make(sinf(yaw) * cosf(pitch), sinf(pitch), -cosf(yaw) * cosf(pitch));
}

void ce_fly_camera_update(ce_fly_camera *fly, ce_camera *camera, const ce_input *input,
                          float dt, bool input_enabled, bool mouse_look)
{
    if (fly == NULL || camera == NULL || input == NULL)
        return;
    if (dt < 0.0f)
        dt = 0.0f;

    float yaw_input = 0.0f;
    float pitch_input = 0.0f;
    float move_x = 0.0f, move_y = 0.0f, move_z = 0.0f;
    bool boost = false;

    if (input_enabled) {
        if (mouse_look) {
            yaw_input += input->mouse_dx * fly->mouse_sensitivity;
            pitch_input -= input->mouse_dy * fly->mouse_sensitivity;
        }
        if (input->key_down[CE_KEY_LEFT])
            yaw_input -= fly->turn_speed * dt;
        if (input->key_down[CE_KEY_RIGHT])
            yaw_input += fly->turn_speed * dt;
        if (input->key_down[CE_KEY_UP])
            pitch_input += fly->turn_speed * dt;
        if (input->key_down[CE_KEY_DOWN])
            pitch_input -= fly->turn_speed * dt;

        if (input->key_down[CE_KEY_W]) move_z += 1.0f;
        if (input->key_down[CE_KEY_S]) move_z -= 1.0f;
        if (input->key_down[CE_KEY_D]) move_x += 1.0f;
        if (input->key_down[CE_KEY_A]) move_x -= 1.0f;
        if (input->key_down[CE_KEY_SPACE] || input->key_down[CE_KEY_E]) move_y += 1.0f;
        if (input->key_down[CE_KEY_LEFT_CONTROL] || input->key_down[CE_KEY_Q] ||
            input->key_down[CE_KEY_C])
            move_y -= 1.0f;
        boost = input->key_down[CE_KEY_LEFT_SHIFT];

        if (input->pad_connected) {
            float deadzone = 0.18f;
            float rx = fabsf(input->pad_right_stick.x) > deadzone ? input->pad_right_stick.x : 0.0f;
            float ry = fabsf(input->pad_right_stick.y) > deadzone ? input->pad_right_stick.y : 0.0f;
            yaw_input += rx * fly->stick_sensitivity * dt;
            pitch_input += ry * fly->stick_sensitivity * dt;
            float lx = fabsf(input->pad_left_stick.x) > deadzone ? input->pad_left_stick.x : 0.0f;
            float ly = fabsf(input->pad_left_stick.y) > deadzone ? input->pad_left_stick.y : 0.0f;
            move_x += lx;
            move_z += ly;
            move_y += input->pad_r2 - input->pad_l2;
            if (fabsf(input->pad_r2 - input->pad_l2) > 0.1f)
                boost = input->pad_r2 > 0.9f || boost;
            if (input->pad_down[CE_PAD_CROSS] || input->pad_down[CE_PAD_L3])
                boost = true;
        }
    }

    fly->yaw_degrees = fmodf(fly->yaw_degrees + yaw_input, 360.0f);
    if (fly->yaw_degrees < 0.0f)
        fly->yaw_degrees += 360.0f;
    fly->pitch_degrees = ce_clampf(fly->pitch_degrees + pitch_input, -89.0f, 89.0f);

    ce_v3 forward = fly_forward(fly->yaw_degrees, fly->pitch_degrees);
    ce_v3 right = ce_v3_normalize(ce_v3_cross(forward, ce_v3_make(0.0f, 1.0f, 0.0f)));
    if (ce_v3_length_sq(right) < 0.25f)
        right = ce_v3_make(1.0f, 0.0f, 0.0f);
    ce_v3 up = ce_v3_make(0.0f, 1.0f, 0.0f);

    ce_v3 move = ce_v3_add(ce_v3_add(ce_v3_scale(right, move_x),
                                     ce_v3_scale(forward, move_z)),
                           ce_v3_scale(up, move_y));
    float move_length = ce_v3_length(move);
    if (move_length > 1.0f)
        move = ce_v3_scale(move, 1.0f / move_length);
    float speed = fly->move_speed * (boost ? fly->boost_multiplier : 1.0f);
    fly->position = ce_v3_add(fly->position, ce_v3_scale(move, speed * dt));

    camera->position = fly->position;
    camera->target = ce_v3_add(fly->position, forward);
    camera->up = ce_v3_make(0.0f, 1.0f, 0.0f);
    camera->fov_y_degrees = ce_clampf(fly->fov_y_degrees, 1.0f, 179.0f);
}

/* --- vector helpers ------------------------------------------------------- */

ce_v3 ce_v3_reflect(ce_v3 v, ce_v3 normal)
{
    float length = ce_v3_length(normal);
    if (length <= 1e-8f)
        return v;
    ce_v3 n = ce_v3_scale(normal, 1.0f / length);
    return ce_v3_sub(v, ce_v3_scale(n, 2.0f * ce_v3_dot(v, n)));
}

ce_v3 ce_v3_project(ce_v3 v, ce_v3 onto)
{
    float length_sq = ce_v3_length_sq(onto);
    if (length_sq <= 1e-12f)
        return ce_v3_make(0, 0, 0);
    return ce_v3_scale(onto, ce_v3_dot(v, onto) / length_sq);
}

ce_v3 ce_v3_reject(ce_v3 v, ce_v3 onto)
{
    return ce_v3_sub(v, ce_v3_project(v, onto));
}

ce_v3 ce_v3_rotate_around(ce_v3 v, ce_v3 axis, float radians)
{
    if (ce_v3_length_sq(axis) <= 1e-12f)
        return v;
    return ce_quat_rotate(ce_quat_from_axis_angle(axis, radians), v);
}

ce_v3 ce_catmull_rom_v3(ce_v3 p0, ce_v3 p1, ce_v3 p2, ce_v3 p3, float t)
{
    t = ce_clampf(t, 0.0f, 1.0f);
    float t2 = t * t;
    float t3 = t2 * t;
    ce_v3 result;
    result.x = 0.5f * ((2.0f * p1.x) + (-p0.x + p2.x) * t +
                       (2.0f * p0.x - 5.0f * p1.x + 4.0f * p2.x - p3.x) * t2 +
                       (-p0.x + 3.0f * p1.x - 3.0f * p2.x + p3.x) * t3);
    result.y = 0.5f * ((2.0f * p1.y) + (-p0.y + p2.y) * t +
                       (2.0f * p0.y - 5.0f * p1.y + 4.0f * p2.y - p3.y) * t2 +
                       (-p0.y + 3.0f * p1.y - 3.0f * p2.y + p3.y) * t3);
    result.z = 0.5f * ((2.0f * p1.z) + (-p0.z + p2.z) * t +
                       (2.0f * p0.z - 5.0f * p1.z + 4.0f * p2.z - p3.z) * t2 +
                       (-p0.z + 3.0f * p1.z - 3.0f * p2.z + p3.z) * t3);
    return result;
}

ce_v3 ce_bezier3_v3(ce_v3 a, ce_v3 b, ce_v3 c, ce_v3 d, float t)
{
    t = ce_clampf(t, 0.0f, 1.0f);
    float u = 1.0f - t;
    float w0 = u * u * u;
    float w1 = 3.0f * u * u * t;
    float w2 = 3.0f * u * t * t;
    float w3 = t * t * t;
    return ce_v3_make(a.x * w0 + b.x * w1 + c.x * w2 + d.x * w3,
                      a.y * w0 + b.y * w1 + c.y * w2 + d.y * w3,
                      a.z * w0 + b.z * w1 + c.z * w2 + d.z * w3);
}

/* --- colours -------------------------------------------------------------- */

ce_color ce_color_from_hsv(float h_degrees, float s, float v, float a)
{
    s = ce_clampf(s, 0.0f, 1.0f);
    v = ce_clampf(v, 0.0f, 1.0f);
    h_degrees = ce_wrapf(h_degrees, 0.0f, 360.0f);
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(h_degrees / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (h_degrees < 60.0f) {
        r = c; g = x;
    } else if (h_degrees < 120.0f) {
        r = x; g = c;
    } else if (h_degrees < 180.0f) {
        g = c; b = x;
    } else if (h_degrees < 240.0f) {
        g = x; b = c;
    } else if (h_degrees < 300.0f) {
        r = x; b = c;
    } else {
        r = c; b = x;
    }
    return ce_color_make(r + m, g + m, b + m, a);
}

void ce_color_to_hsv(ce_color color, float *h_degrees, float *s, float *v)
{
    float r = ce_clampf(color.r, 0.0f, 1.0f);
    float g = ce_clampf(color.g, 0.0f, 1.0f);
    float b = ce_clampf(color.b, 0.0f, 1.0f);
    float max_value = ce_maxf(r, ce_maxf(g, b));
    float min_value = ce_minf(r, ce_minf(g, b));
    float delta = max_value - min_value;

    float h = 0.0f;
    if (delta > 1e-7f) {
        if (max_value == r)
            h = 60.0f * fmodf((g - b) / delta, 6.0f);
        else if (max_value == g)
            h = 60.0f * ((b - r) / delta + 2.0f);
        else
            h = 60.0f * ((r - g) / delta + 4.0f);
    }
    h = ce_wrapf(h, 0.0f, 360.0f);
    if (h_degrees != NULL)
        *h_degrees = h;
    if (s != NULL)
        *s = max_value > 1e-7f ? delta / max_value : 0.0f;
    if (v != NULL)
        *v = max_value;
}

ce_color ce_color_lerp(ce_color a, ce_color b, float t)
{
    t = ce_clampf(t, 0.0f, 1.0f);
    return ce_color_make(ce_lerpf(a.r, b.r, t), ce_lerpf(a.g, b.g, t),
                         ce_lerpf(a.b, b.b, t), ce_lerpf(a.a, b.a, t));
}

ce_color ce_color_scale(ce_color color, float scale)
{
    return ce_color_make(color.r * scale, color.g * scale, color.b * scale,
                         color.a * scale);
}

/* --- springs and damping -------------------------------------------------- */

void ce_spring_init(ce_spring *spring, float value)
{
    if (spring == NULL)
        return;
    spring->position = value;
    spring->velocity = 0.0f;
}

float ce_spring_update(ce_spring *spring, float target, float smooth_time, float dt)
{
    if (spring == NULL)
        return target;
    if (dt <= 0.0f)
        return spring->position;
    if (smooth_time <= 1e-5f) {
        spring->position = target;
        spring->velocity = 0.0f;
        return spring->position;
    }
    /* Semi-implicit integration of a critically damped spring: stable for the
     * large dt values common in frame hitches. */
    float omega = 2.0f / smooth_time;
    float f = omega * dt;
    float decay = 1.0f / (1.0f + f + 0.48f * f * f + 0.235f * f * f * f);
    float change = spring->position - target;
    float temp = (spring->velocity + omega * change) * dt;
    spring->velocity = (spring->velocity - omega * temp) * decay;
    spring->position = target + (change + temp) * decay;
    return spring->position;
}

void ce_spring_impulse(ce_spring *spring, float velocity)
{
    if (spring != NULL)
        spring->velocity += velocity;
}

float ce_smooth_damp(float current, float target, float *velocity, float smooth_time,
                     float dt, float max_speed)
{
    float local_velocity = velocity != NULL ? *velocity : 0.0f;
    if (dt <= 0.0f)
        return current;
    if (smooth_time <= 1e-5f) {
        if (velocity != NULL)
            *velocity = 0.0f;
        return target;
    }
    float omega = 2.0f / smooth_time;
    float x = omega * dt;
    float exp_factor = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    float change = current - target;
    if (max_speed > 0.0f) {
        float max_change = max_speed * smooth_time;
        change = ce_clampf(change, -max_change, max_change);
        target = current - change;
    }
    float temp = (local_velocity + omega * change) * dt;
    local_velocity = (local_velocity - omega * temp) * exp_factor;
    float output = target + (change + temp) * exp_factor;
    if (velocity != NULL)
        *velocity = local_velocity;
    return output;
}

ce_v3 ce_smooth_damp_v3(ce_v3 current, ce_v3 target, ce_v3 *velocity, float smooth_time,
                        float dt, float max_speed)
{
    ce_v3 v = velocity != NULL ? *velocity : ce_v3_make(0, 0, 0);
    ce_v3 result;
    result.x = ce_smooth_damp(current.x, target.x, &v.x, smooth_time, dt, max_speed);
    result.y = ce_smooth_damp(current.y, target.y, &v.y, smooth_time, dt, max_speed);
    result.z = ce_smooth_damp(current.z, target.z, &v.z, smooth_time, dt, max_speed);
    if (velocity != NULL)
        *velocity = v;
    return result;
}

/* --- camera shake --------------------------------------------------------- */

ce_camera_shake ce_camera_shake_default(void)
{
    ce_camera_shake shake;
    memset(&shake, 0, sizeof(shake));
    shake.trauma = 0.0f;
    shake.frequency = 22.0f;
    shake.amplitude = 0.35f;
    shake.rotation_amplitude = 2.5f;
    shake.decay = 1.2f;
    shake.max_trauma = 1.0f;
    shake.time = 0.0f;
    shake.seed = 1337u;
    return shake;
}

void ce_camera_shake_add(ce_camera_shake *shake, float amount)
{
    if (shake == NULL || amount <= 0.0f)
        return;
    float ceiling = shake->max_trauma > 0.0f ? shake->max_trauma : 1.0f;
    shake->trauma = ce_clampf(shake->trauma + amount, 0.0f, ceiling);
}

void ce_camera_shake_update(ce_camera_shake *shake, float dt)
{
    if (shake == NULL || dt <= 0.0f)
        return;
    shake->time += dt;
    shake->trauma = ce_maxf(0.0f, shake->trauma - shake->decay * dt);
}

static float shake_noise(float t, float lane, uint32_t seed)
{
    return ce_noise2(t, lane, seed) * 2.0f - 1.0f;
}

void ce_camera_shake_apply(const ce_camera_shake *shake, ce_camera *camera,
                           ce_v3 *rotation_degrees)
{
    if (rotation_degrees != NULL)
        *rotation_degrees = ce_v3_make(0, 0, 0);
    if (shake == NULL || camera == NULL || shake->trauma <= 0.0f)
        return;
    float ceiling = shake->max_trauma > 0.0f ? shake->max_trauma : 1.0f;
    float amount = ce_clampf(shake->trauma / ceiling, 0.0f, 1.0f);
    amount *= amount;
    float t = shake->time * shake->frequency;
    uint32_t s = shake->seed;

    float ox = shake_noise(t, 1.7f, s + 11u) * shake->amplitude * amount;
    float oy = shake_noise(t, 9.2f, s + 23u) * shake->amplitude * amount;
    float yaw = shake_noise(t, 3.1f, s + 37u) * shake->rotation_amplitude * amount;
    float pitch = shake_noise(t, 5.9f, s + 53u) * shake->rotation_amplitude * amount;
    float roll = shake_noise(t, 8.3f, s + 71u) * shake->rotation_amplitude * amount;

    ce_v3 forward = ce_v3_normalize(ce_v3_sub(camera->target, camera->position));
    if (ce_v3_length_sq(forward) < 0.5f)
        forward = ce_v3_make(0, 0, -1);
    ce_v3 right = ce_v3_cross(forward, camera->up);
    if (ce_v3_length_sq(right) < 1e-6f)
        right = ce_v3_make(1, 0, 0);
    right = ce_v3_normalize(right);
    ce_v3 up = ce_v3_normalize(ce_v3_cross(right, forward));

    ce_v3 offset = ce_v3_add(ce_v3_scale(right, ox), ce_v3_scale(up, oy));
    camera->position = ce_v3_add(camera->position, offset);
    camera->target = ce_v3_add(camera->target, offset);
    if (rotation_degrees != NULL)
        *rotation_degrees = ce_v3_make(pitch, yaw, roll);
}
