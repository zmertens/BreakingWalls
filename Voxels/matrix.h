#ifndef MATRIX_H
#define MATRIX_H
#include <math.h>

class matrix
{
public:
    static constexpr auto MAT_PI_VAL =
#if !defined(M_PI)
        3.14159265358979323846f;
#else
#include <cmath>
    M_PI;
#endif

    static constexpr float to_degrees(const float radians) noexcept
    {
        return radians * 180.0f / MAT_PI_VAL;
    }

    static constexpr float to_radians(const float degrees) noexcept
    {
        return degrees * MAT_PI_VAL / 180.0f;
    }

    template <typename T>
    static constexpr auto clamp(T value, T min, T max) noexcept
    {
        if (value < min)
        {
            return min;
        }
        if (value > max)
        {
            return max;
        }
        return value;
    }

    template <typename Sign>
    static constexpr auto sign(Sign value) noexcept
    {
        return (value > 0) - (value < 0);
    }

    template <typename T>
    static T lerp(const T a, const T b, const T t) noexcept
    {
        return a + (b - a) * t;
    }

    static void normalize(float* x, float* y, float* z) noexcept;

    static void identity(float* matrix) noexcept;

    static void translate(float* matrix, float dx, float dy, float dz) noexcept;

    static void rotate(float* matrix, float x, float y, float z, float angle) noexcept;

    static void vec_multiply(float* vector, const float* a, const float* b) noexcept;

    static void multiply(float* matrix, const float* a, const float* b) noexcept;

    static void apply(float* data, const float* matrix, int count, int offset, int stride) noexcept;

    static void frustum_planes(float planes[6][4], int radius, const float* matrix) noexcept;

    static void frustum(
        float* matrix, float left, float right, float bottom,
        float top, float znear, float zfar) noexcept;

    static void perspective(
        float* matrix, float fov, float aspect,
        float znear, float zfar) noexcept;

    static void ortho(
        float* matrix,
        float left, float right, float bottom, float top, float znear, float zfar) noexcept;

    static void set_2d(float* matrix, int width, int height) noexcept;

    static void set_3d(
        float* matrix, int width, int height,
        float x, float y, float z, float rx, float ry,
        float fov, int orthographic, int radius) noexcept;

    static void set_item(float* matrix, int width, int height, int scale) noexcept;

    static void compute_sight_vector(float rx, float ry, float& vx, float& vy, float& vz) noexcept;

    static void compute_motion_vector(int flying, int sz, int sx, float rx, float ry,
                                      float* vx, float* vy, float* vz) noexcept;
}; // class

#endif
