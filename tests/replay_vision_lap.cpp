#include "control.h"
#include "image.h"
#include "image_preprocess.h"
#include "ring_tracker.h"
#include "roi_recorder.h"
#include "zebra_finish.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "Usage: %s <aicar_frames.bin>\n", argv[0]);
        return 2;
    }

    std::ifstream in(argv[1], std::ios::binary);
    if (!in.good()) {
        std::fprintf(stderr, "Cannot open %s\n", argv[1]);
        return 1;
    }

    RoiFileHeader fhdr{};
    in.read(reinterpret_cast<char *>(&fhdr), sizeof(fhdr));
    if (!in.good() || std::memcmp(fhdr.magic, "AICRROI1", 8) != 0 ||
        fhdr.width != MAX_VIDEO_POINT || fhdr.height != MAX_VIDEO_LINE ||
        fhdr.frame_header_size != sizeof(RoiFrameHeader) ||
        fhdr.frame_pixel_bytes != MAX_VIDEO_LINE * MAX_VIDEO_POINT) {
        std::fprintf(stderr, "Invalid AICRROI1 header\n");
        return 1;
    }

    size_t total = 0;
    size_t diffs = 0;
    RoiFrameHeader rhdr{};
    std::vector<uint8_t> pixels(fhdr.frame_pixel_bytes);

    while (in.read(reinterpret_cast<char *>(&rhdr), sizeof(rhdr))) {
        if (!in.read(reinterpret_cast<char *>(pixels.data()), static_cast<std::streamsize>(pixels.size()))) {
            std::fprintf(stderr, "Truncated frame at index %zu\n", total);
            return 1;
        }
        std::memcpy(&g_VideoImageData[0][0], pixels.data(), pixels.size());
        uint32_t hist[256] = {};
        for (size_t i = 0; i < pixels.size(); ++i) ++hist[pixels[i]];
        binary_threshold = image_preprocess::ComputeOtsuThreshold(hist, static_cast<uint32_t>(pixels.size()));

        Search();
        calcTurningCenter();

        const float center_f = Image_GetTurningCenterF();
        const auto diag = Image_GetPathDiagnostics();
        const auto zebra = Image_GetZebraObservation();
        ImagePoint ring_pt{-1, -1};
        const bool ring_det = Image_GetTargetRingCenter(&ring_pt);

        const bool mismatch =
            (std::fabs(center_f - rhdr.turning_center_f) > 0.05f) ||
            (static_cast<uint8_t>(diag.corridor_state) != rhdr.corridor_state) ||
            (ring_det != ((rhdr.flags & ROI_FLAG_RING_DETECTED) != 0)) ||
            (zebra.detected != ((rhdr.flags & ROI_FLAG_ZEBRA_DETECTED) != 0));
        if (mismatch) {
            ++diffs;
            if (diffs <= 20) {
                std::printf("DIFF frame=%u rec_c=%.2f cur_c=%.2f cor=%u/%u ring=%d/%d zebra=%d/%d\n",
                            rhdr.frame_id, rhdr.turning_center_f, center_f,
                            rhdr.corridor_state, static_cast<unsigned>(diag.corridor_state),
                            (rhdr.flags & ROI_FLAG_RING_DETECTED) ? 1 : 0, ring_det ? 1 : 0,
                            (rhdr.flags & ROI_FLAG_ZEBRA_DETECTED) ? 1 : 0, zebra.detected ? 1 : 0);
            }
        }
        ++total;
    }

    std::printf("Replayed %zu frames, diffs=%zu, recorded_drops=%llu\n",
                total, diffs, static_cast<unsigned long long>(fhdr.drops));
    return diffs == 0 ? 0 : 3;
}
