#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace bassdeamon {

// Complex forward FFT for the monitor: Stockham radix-4, single precision,
// split real/imaginary arrays so the compiler can use SSE and NEON. No bit
// reversal and no allocation. Sizes are powers of two up to maxSize.
template<size_t maxSize>
class FastFft {
public:
    FastFft() noexcept {
        for (size_t i = 0; i < maxSize; ++i) {
            const double angle = -6.283185307179586 * double(i) / double(maxSize);
            cosine[i] = float(std::cos(angle));
            sine[i] = float(std::sin(angle));
        }
    }
    // Transforms re/im in place.
    void transform(float* re, float* im, size_t size) noexcept {
        float *xr = re, *xi = im, *yr = workRe.data(), *yi = workIm.data();
        size_t groups = size, width = 1;
        for (; groups >= 4; groups /= 4, width *= 4) {
            const size_t quarter = groups / 4, step = maxSize / groups;
            if (width == 1) firstStage(xr, xi, yr, yi, quarter, step);
            else for (size_t j = 0; j < quarter; ++j)
                butterfly(xr + width * j, xi + width * j, yr + width * 4 * j, yi + width * 4 * j,
                          width * quarter, width, step * j);
            std::swap(xr, yr);
            std::swap(xi, yi);
        }
        if (groups == 2) {
            pairs(xr, xi, yr, yi, width);
            std::swap(xr, yr);
            std::swap(xi, yi);
        }
        if (xr != re) {
            std::memcpy(re, xr, size * sizeof(float));
            std::memcpy(im, xi, size * sizeof(float));
        }
    }
private:
    void firstStage(const float* __restrict xr, const float* __restrict xi, float* __restrict yr, float* __restrict yi,
                    size_t quarter, size_t step) const noexcept {
        for (size_t j = 0; j < quarter; ++j)
            butterfly(xr + j, xi + j, yr + 4 * j, yi + 4 * j, quarter, 1, step * j);
    }
    void butterfly(const float* __restrict xr, const float* __restrict xi, float* __restrict yr, float* __restrict yi,
                   size_t stride, size_t width, size_t root) const noexcept {
        const float c1 = cosine[root], s1 = sine[root], c2 = cosine[2 * root], s2 = sine[2 * root];
        const float c3 = cosine[3 * root], s3 = sine[3 * root];
        const float *ar = xr, *br = xr + stride, *cr = xr + 2 * stride, *dr = xr + 3 * stride;
        const float *ai = xi, *bi = xi + stride, *ci = xi + 2 * stride, *di = xi + 3 * stride;
        float *y0r = yr, *y1r = yr + width, *y2r = yr + 2 * width, *y3r = yr + 3 * width;
        float *y0i = yi, *y1i = yi + width, *y2i = yi + 2 * width, *y3i = yi + 3 * width;
#if defined(__clang__)
#pragma clang loop vectorize(assume_safety)
#elif defined(__GNUC__)
#pragma GCC ivdep
#endif
        for (size_t k = 0; k < width; ++k) {
            const float sr = ar[k] + cr[k], si = ai[k] + ci[k], tr = ar[k] - cr[k], ti = ai[k] - ci[k];
            const float ur = br[k] + dr[k], ui = bi[k] + di[k], vr = br[k] - dr[k], vi = bi[k] - di[k];
            const float p1r = tr + vi, p1i = ti - vr, p2r = sr - ur, p2i = si - ui, p3r = tr - vi, p3i = ti + vr;
            y0r[k] = sr + ur;               y0i[k] = si + ui;
            y1r[k] = c1 * p1r - s1 * p1i;   y1i[k] = c1 * p1i + s1 * p1r;
            y2r[k] = c2 * p2r - s2 * p2i;   y2i[k] = c2 * p2i + s2 * p2r;
            y3r[k] = c3 * p3r - s3 * p3i;   y3i[k] = c3 * p3i + s3 * p3r;
        }
    }
    static void pairs(const float* __restrict xr, const float* __restrict xi, float* __restrict yr, float* __restrict yi,
                      size_t width) noexcept {
        for (size_t k = 0; k < width; ++k) {
            yr[k] = xr[k] + xr[k + width];
            yi[k] = xi[k] + xi[k + width];
            yr[k + width] = xr[k] - xr[k + width];
            yi[k + width] = xi[k] - xi[k + width];
        }
    }
    std::array<float, maxSize> cosine{}, sine{}, workRe{}, workIm{};
};

// 10 log10(power), at most 1e-4 dB off, written so the loop vectorises.
inline float powerDb(float power) noexcept {
    std::uint32_t bits;
    std::memcpy(&bits, &power, sizeof(bits));
    const std::int32_t offset = std::int32_t(bits) - 0x3f3504f3; // mantissa in [sqrt(.5), sqrt(2))
    const std::int32_t exponent = offset >> 23;
    const std::uint32_t mantissa = std::uint32_t(offset & 0x007fffff) + 0x3f3504f3u;
    float m;
    std::memcpy(&m, &mantissa, sizeof(m));
    const float s = (m - 1.f) / (m + 1.f), z = s * s;
    const float natural = 2.f * s * (1.f + z * (1.f / 3 + z * (1.f / 5 + z * (1.f / 7 + z / 9))));
    return 3.01029995664f * float(exponent) + 4.34294481903f * natural;
}
} // namespace bassdeamon
