// SPDX-License-Identifier: GPL-3.0-or-later
// Pure-CPU unit tests for ForeignPost helpers (swapchain HDR10 detection, HdrState resolution,
// encode/composite push constants, and live hdr_refresh_levels on foreign HDR10 frames).
#include <cmath>

#include "test_framework.h"

#include "extras/foreign_post.h"
#include "extras/hdr_math.h"

NXTEST_GROUP(foreign_post)

namespace {
namespace hdr = nxrt::extras;
}  // namespace

NXTEST(foreign_hdr10_format_detection) {
    CHECK(hdr::foreign_is_hdr10(VK_FORMAT_A2B10G10R10_UNORM_PACK32));
    CHECK(hdr::foreign_is_hdr10(VK_FORMAT_A2R10G10B10_UNORM_PACK32));
    CHECK(!hdr::foreign_is_hdr10(VK_FORMAT_B8G8R8A8_UNORM));
    CHECK(!hdr::foreign_is_hdr10(VK_FORMAT_R8G8B8A8_UNORM));
    CHECK(!hdr::foreign_is_hdr10(VK_FORMAT_R16G16B16A16_SFLOAT));
    CHECK(!hdr::foreign_is_hdr10(VK_FORMAT_UNDEFINED));
}

NXTEST(foreign_hdr_state_resolution) {
    hdr::HdrSettings cfg;
    cfg.mode = hdr::HdrMode::On;
    cfg.peak_nits = 1200.0;
    cfg.paper_white_nits = 220.0;
    cfg.highlight_boost = 1.0;

    const hdr::HdrState sdr = hdr::resolve_foreign_hdr_state(cfg, VK_FORMAT_B8G8R8A8_UNORM, false, 0.0f, 80.0f);
    CHECK(!sdr.scene_hdr);
    CHECK(sdr.output == hdr::OutputKind::Sdr8);
    CHECK(std::fabs(sdr.paper_white_nits - 220.0f) < 1e-4f);
    CHECK(std::fabs(sdr.peak_nits - 1200.0f) < 1e-4f);
    CHECK(std::fabs(sdr.peak_ratio - 1.0f) < 1e-4f);

    const hdr::HdrState h10 = hdr::resolve_foreign_hdr_state(cfg, VK_FORMAT_A2B10G10R10_UNORM_PACK32, true, 1000.0f, 160.0f);
    CHECK(!h10.scene_hdr);
    CHECK(h10.output == hdr::OutputKind::Hdr10);
    CHECK(h10.display_hdr);
    CHECK(std::fabs(h10.paper_white_nits - 220.0f) < 1e-4f);
    CHECK(std::fabs(h10.peak_nits - 1200.0f) < 1e-4f);
    CHECK(h10.peak_ratio > 2.0f);

    hdr::HdrSettings auto_cfg;
    const hdr::HdrState auto_h10 = hdr::resolve_foreign_hdr_state(auto_cfg, VK_FORMAT_A2R10G10B10_UNORM_PACK32, true, 1000.0f, 160.0f);
    CHECK(auto_h10.output == hdr::OutputKind::Hdr10);
    CHECK(std::fabs(auto_h10.paper_white_nits - 160.0f) < 1e-4f);
    CHECK(std::fabs(auto_h10.peak_nits - 1000.0f) < 1e-4f);
}

NXTEST(foreign_encode_and_composite_push_constants) {
    hdr::PictureLive neutral{};
    hdr::HdrPatternLive no_pat{};
    const hdr::ForeignEncodeConstants sdr_plain =
        hdr::build_foreign_encode_push(1920, 1080, false, 203.0f, 1000.0f, 1.0f, false, neutral, no_pat);
    CHECK(sdr_plain.p[0] == 0.0f);
    CHECK(sdr_plain.p[3] == 0.0f);
    CHECK(sdr_plain.adj[0] == 1.0f && sdr_plain.adj[1] == 1.0f && sdr_plain.adj[2] == 0.0f && sdr_plain.adj[3] == 1.0f);
    CHECK(sdr_plain.ui[1] == 0.0f && sdr_plain.ui[2] == 0.0f);

    hdr::PictureLive vivid{1.10f, 1.15f, -0.03f, 1.05f, true};
    const hdr::ForeignEncodeConstants sdr_graded =
        hdr::build_foreign_encode_push(1920, 1080, false, 203.0f, 1000.0f, 1.0f, true, vivid, no_pat);
    CHECK(sdr_graded.p[0] == 0.0f);
    CHECK(sdr_graded.p[3] == 1.0f);
    CHECK(std::fabs(sdr_graded.adj[0] - 1.10f) < 1e-5f);
    CHECK(std::fabs(sdr_graded.adj[1] - 1.15f) < 1e-5f);
    CHECK(std::fabs(sdr_graded.adj[2] + 0.03f) < 1e-5f);
    CHECK(std::fabs(sdr_graded.adj[3] - 1.05f) < 1e-5f);
    CHECK(sdr_graded.ui[1] == 0.0f);   // deband disabled outside HDR10

    hdr::HdrPatternLive peak_pat{hdr::HdrPattern::Peak, 900.0f};
    const hdr::ForeignEncodeConstants h10 =
        hdr::build_foreign_encode_push(3840, 2160, true, 250.0f, 1000.0f, 3.2f, true, vivid, peak_pat);
    CHECK(h10.p[0] == 2.0f);
    CHECK(h10.p[1] == 250.0f);
    CHECK(h10.p[2] == 1000.0f);
    CHECK(h10.p[3] == 1.0f);
    CHECK(h10.src[0] == 3840.0f && h10.src[1] == 2160.0f);
    CHECK(std::fabs(h10.src[3] - 3.2f) < 1e-5f);
    CHECK(h10.scn[0] == 0.0f && h10.scn[1] == 0.0f && h10.scn[2] == 1.0f && h10.scn[3] == 1.0f);
    CHECK(h10.ui[0] == 1.0f && h10.ui[1] == 1.0f && h10.ui[2] == 1.0f && h10.ui[3] == 900.0f);

    const hdr::ForeignCompositeConstants comp = hdr::build_foreign_composite_push(250.0f, 1000.0f);
    CHECK(comp.p[0] == 2.0f);
    CHECK(comp.p[1] == 250.0f);
    CHECK(comp.p[2] == 1000.0f);
    CHECK(comp.p[3] == 0.0f);
}

NXTEST(foreign_hdr10_refresh_levels_updates_state) {
    const hdr::Settings prev_settings = hdr::settings();
    const hdr::HdrState prev_state = hdr::hdr_state();

    hdr::Settings cur = prev_settings;
    cur.hdr.mode = hdr::HdrMode::On;
    cur.hdr.peak_nits = 800.0;
    cur.hdr.paper_white_nits = 200.0;
    cur.hdr.highlight_boost = 0.0;
    hdr::set_settings(cur);

    const hdr::HdrState seeded = hdr::resolve_foreign_hdr_state(
        cur.hdr, VK_FORMAT_A2B10G10R10_UNORM_PACK32, true, 1000.0f, 200.0f);
    hdr::hdr_set_state(seeded);
    hdr::hdr_refresh_levels();

    hdr::HdrState after = hdr::hdr_state();
    CHECK(!after.scene_hdr);
    CHECK(after.output == hdr::OutputKind::Hdr10);
    CHECK(std::fabs(after.peak_nits - 800.0f) < 1e-4f);
    CHECK(std::fabs(after.paper_white_nits - 200.0f) < 1e-4f);
    CHECK(std::fabs(after.peak_ratio - 1.0f) < 1e-4f);

    cur.hdr.highlight_boost = 1.0;
    hdr::set_settings(cur);
    hdr::hdr_refresh_levels();
    after = hdr::hdr_state();
    CHECK(after.peak_ratio > 1.5f);

    hdr::set_settings(prev_settings);
    hdr::hdr_set_state(prev_state);
}
