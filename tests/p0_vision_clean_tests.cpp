#include "image_preprocess.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <random>
#include <string>

namespace {

constexpr int kWidth = 160;
constexpr int kHeight = 97;
constexpr int kPixels = kWidth * kHeight;
constexpr int kBlockLimit = 10;
constexpr int kMinCurveWidth = 3;

using Histogram = std::array<std::uint32_t, 256>;
using BinaryRow = std::uint8_t[kWidth];
using WhiteBlockRow = image_preprocess::WhiteBlockRow<kBlockLimit>;

void Require(bool condition, const std::string &message)
{
    if(condition) return;
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
}

int OpenCV4OtsuReference(const Histogram &hist, std::uint32_t total)
{
    const double scale = 1.0 / total;
    double overall_mean = 0;
    for(int bin = 0; bin < 256; ++bin) overall_mean += bin * static_cast<double>(hist[bin]);
    overall_mean *= scale;

    int chosen = 0;
    double max_score = 0, left_mean = 0, left_probability = 0;
    for(int bin = 0; bin < 256; ++bin)
    {
        const double bin_probability = hist[bin] * scale;
        const double previous_moment = left_mean * left_probability;
        left_mean = previous_moment;
        left_probability += bin_probability;
        const double right_probability = 1.0 - left_probability;
        if(left_probability < FLT_EPSILON || right_probability < FLT_EPSILON ||
           left_probability > 1.0 - FLT_EPSILON || right_probability > 1.0 - FLT_EPSILON) continue;

        left_mean = (previous_moment + bin * bin_probability) / left_probability;
        const double right_mean = (overall_mean - left_probability * left_mean) / right_probability;
        const double score = left_probability * right_probability *
                             (left_mean - right_mean) * (left_mean - right_mean);
        if(score <= max_score) continue;
        max_score = score;
        chosen = bin;
    }
    return chosen;
}

void CheckOtsu(const Histogram &hist, const std::string &name, int expected = -1)
{
    const auto total = std::accumulate(hist.begin(), hist.end(), std::uint32_t{0});
    const int reference = total == 0 ? 0 : OpenCV4OtsuReference(hist, total);
    const int actual = image_preprocess::ComputeOtsuThreshold(hist.data(), total);
    Require(expected == -1 || reference == expected, name + ": unexpected reference threshold");
    Require(actual == reference, name + ": expected " + std::to_string(reference) +
                                 ", got " + std::to_string(actual));
}

void TestOtsu()
{
    int edge_cases = 0;
    const auto check_edge = [&](const Histogram &hist, const char *name, int expected = -1) {
        CheckOtsu(hist, name, expected);
        ++edge_cases;
    };
    check_edge({}, "empty histogram", 0);
    for(int level : {0, 255, 130, 17})
    {
        Histogram hist{};
        hist[level] = kPixels;
        check_edge(hist, "single level", 0);
    }
    Histogram hist{};
    hist[22] = hist[198] = kPixels / 2;
    check_edge(hist, "bimodal empty-bin plateau", 22);
    hist = {};
    hist[32] = hist[224] = kPixels / 4;
    hist[128] = kPixels / 2;
    check_edge(hist, "symmetric tie between occupied bins", 32);
    hist.fill(1);
    check_edge(hist, "uniform distribution", 127);
    hist = {};
    hist[3] = 1;
    hist[250] = kPixels - 1;
    check_edge(hist, "one shadow pixel");
    hist[250] = (1u << 23) - 1;
    check_edge(hist, "class mass equal to float epsilon", 3);
    hist[250] = (1u << 24) - 1;
    check_edge(hist, "class mass below float epsilon", 0);

    std::mt19937 random(20261208);
    constexpr int kRandomCases = 256;
    for(int sample = 0; sample < kRandomCases; ++sample)
    {
        hist = {};
        const int base = random() % 256;
        for(int pixel = 0; pixel < kPixels; ++pixel)
        {
            int level = base;
            switch(sample % 4)
            {
                case 0: level = random() % 256; break;
                case 1: level = (base + (random() % 9) * 23) % 256; break;
                case 2:
                {
                    const int center = pixel < kPixels / 3 ? 40 + base / 6 : 155 + base / 5;
                    const int offset = random() % 33;
                    level = center + offset - static_cast<int>(random() % 33);
                    break;
                }
                default: if(random() % 200 == 0) level = random() % 256; break;
            }
            ++hist[level];
        }
        CheckOtsu(hist, "random histogram " + std::to_string(sample));
    }
    std::cout << "PASS: OpenCV 4 Otsu reference parity (" << edge_cases << " edge cases, "
              << kRandomCases << " random histograms)\n";
}

void TestRoiCopy()
{
    std::mt19937 random(97);
    constexpr int kFrames = 32;
    for(int frame = 0; frame < kFrames; ++frame)
    {
        std::uint8_t source[kHeight][kWidth + 7];
        std::uint8_t flipped[kHeight][kWidth], actual[kHeight][kWidth];
        std::uint32_t hist[256] = {};
        Histogram expected_hist{};
        for(auto &row : source) for(auto &pixel : row) pixel = static_cast<std::uint8_t>(random());
        for(int row = 0; row < kHeight; ++row)
        {
            for(int col = 0; col < kWidth; ++col)
                flipped[kHeight - 1 - row][kWidth - 1 - col] = source[row][col];
            image_preprocess::CopyMirroredGrayRow(source[row], actual[row], hist);
        }
        for(int row = 0; row < kHeight; ++row)
            for(int col = 0; col < kWidth; ++col)
            {
                const auto expected_pixel = flipped[kHeight - 1 - row][col];
                Require(actual[row][col] == expected_pixel, "ROI pixel layout");
                ++expected_hist[expected_pixel];
            }
        Require(std::equal(expected_hist.begin(), expected_hist.end(), hist), "ROI histogram");
    }
    std::cout << "PASS: ROI copy and histogram parity (" << kFrames << " padded 160x97 frames)\n";
}

WhiteBlockRow ReferenceWhiteBlocks(const BinaryRow &pixels, std::uint8_t threshold, int min_width)
{
    WhiteBlockRow result;
    int begin = -1;
    for(int col = 0; col <= kWidth && result.count < kBlockLimit; ++col)
    {
        if(col < kWidth && pixels[col] > threshold)
        {
            if(begin < 0) begin = col;
        }
        else if(begin >= 0)
        {
            if(col - begin >= min_width)
            {
                result.left[result.count] = begin;
                result.right[result.count++] = col - 1;
            }
            begin = -1;
        }
    }
    return result;
}

template<class Blocks>
bool SameBlocks(const Blocks &actual, const WhiteBlockRow &expected)
{
    return actual.count == expected.count &&
           std::equal(expected.left, expected.left + expected.count, actual.left) &&
           std::equal(expected.right, expected.right + expected.count, actual.right);
}

void CheckWhiteBlocks(const BinaryRow &pixels, std::uint8_t threshold, const std::string &name)
{
    const auto cached = image_preprocess::ScanWhiteBlocks<kBlockLimit, kMinCurveWidth>(pixels, threshold);
    const auto filtered = image_preprocess::FilterWhiteBlocks(cached);
    Require(SameBlocks(cached, ReferenceWhiteBlocks(pixels, threshold, 1)), name + ": width-1 prefix");
    Require(SameBlocks(filtered, ReferenceWhiteBlocks(pixels, threshold, 3)), name + ": width-3 filter");
}

void TestWhiteBlocks()
{
    constexpr std::uint8_t kThreshold = 130;
    BinaryRow pixels{};
    CheckWhiteBlocks(pixels, kThreshold, "all black");
    std::fill_n(pixels, kWidth, 255);
    CheckWhiteBlocks(pixels, kThreshold, "all white");
    for(int col = 0; col < kWidth; ++col) pixels[col] = kThreshold + col % 2;
    CheckWhiteBlocks(pixels, kThreshold, "alternating at threshold");
    std::fill_n(pixels, kWidth, 0);
    for(int index = 0; index < kBlockLimit; ++index) pixels[2 * index] = 255;
    for(int index = 0; index <= kBlockLimit; ++index)
        std::fill_n(pixels + 40 + 4 * index, 3, 255);
    CheckWhiteBlocks(pixels, kThreshold, "all qualifying runs after width-1 cap");
    std::fill_n(pixels, kWidth, 0);
    std::fill_n(pixels + kWidth - 3, 3, 255);
    CheckWhiteBlocks(pixels, kThreshold, "run ends at right boundary");

    std::mt19937 random(160);
    constexpr int kRandomRows = 1000;
    for(int sample = 0; sample < kRandomRows; ++sample)
    {
        const auto ratio = random() % 101;
        for(auto &pixel : pixels) pixel = random() % 100 < ratio ? 255 : 0;
        CheckWhiteBlocks(pixels, kThreshold, "random row " + std::to_string(sample));
    }
    std::cout << "PASS: capped white-block scan/filter parity (5 edge cases, "
              << kRandomRows << " random 160-pixel rows)\n";
}

}

int main()
{
    TestOtsu();
    TestRoiCopy();
    TestWhiteBlocks();
}
