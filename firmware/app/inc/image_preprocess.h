#ifndef APP_IMAGE_PREPROCESS_H
#define APP_IMAGE_PREPROCESS_H

#include <algorithm>
#include <cstdint>
#include <limits>

namespace image_preprocess {

inline std::uint8_t ComputeOtsuThreshold(const std::uint32_t hist[256], std::uint32_t total_pixels)
{
    if(total_pixels == 0) return 0;
    std::uint64_t moment = 0;
    for(int level = 0; level < 256; ++level)
        moment += static_cast<std::uint64_t>(level) * hist[level];

    const double scale = 1.0 / total_pixels;
    const double mean = static_cast<double>(moment) * scale;
    const double epsilon = std::numeric_limits<float>::epsilon();
    double q1 = 0.0, mean1 = 0.0, best_variance = 0.0;
    std::uint8_t threshold = 0;
    for(int level = 0; level < 256; ++level)
    {
        const double probability = hist[level] * scale;
        mean1 *= q1;
        q1 += probability;
        const double q2 = 1.0 - q1;
        if(std::min(q1, q2) < epsilon || std::max(q1, q2) > 1.0 - epsilon) continue;

        mean1 = (mean1 + level * probability) / q1;
        const double mean2 = (mean - q1 * mean1) / q2;
        const double difference = mean1 - mean2;
        const double variance = q1 * q2 * difference * difference;
        if(variance > best_variance)
        {
            best_variance = variance;
            threshold = static_cast<std::uint8_t>(level);
        }
    }
    return threshold;
}

template<int Width>
inline void CopyMirroredGrayRow(const std::uint8_t *src, std::uint8_t (&dst)[Width],
                                std::uint32_t (&hist)[256])
{
    for(int col = 0; col < Width; ++col)
    {
        const std::uint8_t value = src[Width - 1 - col];
        dst[col] = value;
        ++hist[value];
    }
}

template<int Limit>
struct WhiteBlockRow {
    int count = 0;
    int left[Limit] = {};
    int right[Limit] = {};
};

template<int Limit, int MinCurveWidth>
struct CachedWhiteBlockRow {
    int count = 0;
    int stored_count = 0;
    int left[2 * Limit] = {};
    int right[2 * Limit] = {};
};

template<int Limit, int MinCurveWidth, int Width>
inline CachedWhiteBlockRow<Limit, MinCurveWidth> ScanWhiteBlocks(
    const std::uint8_t (&pixels)[Width], std::uint8_t threshold)
{
    CachedWhiteBlockRow<Limit, MinCurveWidth> blocks;
    int wide_count = 0;
    for(int col = 0; col < Width && wide_count < Limit;)
    {
        if(pixels[col] <= threshold) { ++col; continue; }
        const int begin = col;
        do { ++col; } while(col < Width && pixels[col] > threshold);
        const bool wide = col - begin >= MinCurveWidth;
        if(blocks.stored_count < Limit || wide)
        {
            blocks.left[blocks.stored_count] = begin;
            blocks.right[blocks.stored_count++] = col - 1;
        }
        wide_count += wide;
    }
    blocks.count = std::min(blocks.stored_count, Limit);
    return blocks;
}

template<int Limit, int MinCurveWidth>
inline WhiteBlockRow<Limit> FilterWhiteBlocks(const CachedWhiteBlockRow<Limit, MinCurveWidth> &cached)
{
    WhiteBlockRow<Limit> blocks;
    for(int block = 0; block < cached.stored_count && blocks.count < Limit; ++block)
    {
        if(cached.right[block] - cached.left[block] + 1 < MinCurveWidth) continue;
        blocks.left[blocks.count] = cached.left[block];
        blocks.right[blocks.count++] = cached.right[block];
    }
    return blocks;
}

}

#endif
