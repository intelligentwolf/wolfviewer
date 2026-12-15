/**
 * @file wolfroadsmath_test.cpp
 * @brief Unit tests & WT Atlantic 015 regression check for WolfRoadsMath & WolfRoadsGen.
 */

#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>

#include "../wolfroadsmath.h"
#include "../wolfroadsgen.h"

namespace
{
    using namespace WolfRoadsMath;

    void testGentleCoastalHills()
    {
        Params p;
        p.mode = MODE_AUTO;
        p.style = STYLE_ASPHALT;
        p.widthM = 6.5f;
        p.maxGrade = 0.16f;
        p.terraformGround = true;
        p.regionSizeM = 512.f;

        // Curved 220 m route over two gentle hills (+6 m and +8 m above 23 m shoreline)
        auto q = [](float x, float y, float& gz, float& wz) -> bool
        {
            wz = 20.f;
            float dx1 = (x - 140.f) / 42.f;
            float dx2 = (x - 240.f) / 45.f;
            float ridge = 23.0f + 6.0f * std::exp(-dx1 * dx1) + 8.0f * std::exp(-dx2 * dx2);
            // Gentle cross-slope < 5%
            gz = ridge + 0.04f * (y - 200.f);
            return true;
        };

        std::vector<Vec2> wps = {
            { 60.f, 195.f },
            { 110.f, 205.f },
            { 170.f, 215.f },
            { 235.f, 200.f },
            { 290.f, 190.f }
        };

        Plan plan = buildPlan(wps, p, q, {});
        assert(plan.valid);
        assert(plan.tunnelSpanCount == 0);
        for (const Segment& s : plan.segments)
        {
            assert(s.kind == SPAN_GROUND);
            assert(s.grade <= p.maxGrade + 0.02f);
        }
        std::printf("[PASS] testGentleCoastalHills: ground=%.1f m, tunnels=%d, maxGrade=%.3f\n",
                    plan.groundLengthM, plan.tunnelSpanCount, plan.maxObservedGrade);
    }

    void testBridgeToRisingShore()
    {
        Params p;
        p.mode = MODE_AUTO;
        p.style = STYLE_ASPHALT;
        p.widthM = 6.5f;
        p.maxGrade = 0.16f;
        p.terraformGround = true;
        p.regionSizeM = 512.f;

        // Water channel x in [60, 140] (bed 16 m < water 20 m), then shore rising sharply at 26% from 20.5 m to 34 m
        auto q = [](float x, float /*y*/, float& gz, float& wz) -> bool
        {
            wz = 20.f;
            if (x < 60.f) gz = 22.8f;
            else if (x <= 140.f) gz = 16.0f + 4.0f * std::pow((std::fabs(x - 100.f) / 40.f), 3.0f);
            else gz = 20.2f + std::min(15.0f, 0.26f * (x - 140.f));
            return true;
        };

        std::vector<Vec2> wps = { { 40.f, 200.f }, { 220.f, 200.f } };
        Plan plan = buildPlan(wps, p, q, {});
        assert(plan.valid);
        assert(plan.bridgeSpanCount == 1);

        // Verify zero V-dip or sharp /\ hump at bridge-to-shore transition
        float maxPitchJump = 0.f;
        for (size_t i = 1; i < plan.samples.size(); ++i)
        {
            const float ds = std::max(0.1f, plan.samples[i].s - plan.samples[i - 1].s);
            const float g = (plan.samples[i].pos.z - plan.samples[i - 1].pos.z) / ds;
            // On the rising shoreline land past the abutment (x > 141), slope must never dip downward or exceed maxGrade
            if (plan.samples[i].kind == SPAN_GROUND && plan.samples[i].pos.x > 141.f && plan.samples[i].pos.x < 185.f)
            {
                assert(g >= -0.01f);
                assert(g <= p.maxGrade + 0.025f);
            }
            if (i + 1 < plan.samples.size())
            {
                const float dsNext = std::max(0.1f, plan.samples[i + 1].s - plan.samples[i].s);
                const float gNext = (plan.samples[i + 1].pos.z - plan.samples[i].pos.z) / dsNext;
                maxPitchJump = std::max(maxPitchJump, std::fabs(gNext - g));
            }
        }
        assert(maxPitchJump < 0.08f);
        std::printf("[PASS] testBridgeToRisingShore: maxPitchJump=%.4f, maxGrade=%.3f\n",
                    maxPitchJump, plan.maxObservedGrade);
    }

    void testSheerCliffTunnelAndSealedPortal()
    {
        Params p;
        p.mode = MODE_AUTO;
        p.style = STYLE_ASPHALT;
        p.widthM = 6.5f;
        p.maxGrade = 0.16f;
        p.terraformGround = true;
        p.regionSizeM = 512.f;

        // Sea bridges at x < 90 and x > 190, sheer 43 m rock headland across x in [95, 185] (height +23 m over water)
        auto q = [](float x, float /*y*/, float& gz, float& wz) -> bool
        {
            wz = 20.f;
            if (x < 85.f || x > 195.f) gz = 17.5f;
            else
            {
                float u = (x - 85.f) / 110.f;
                float s = std::sin(u * 3.14159265f);
                gz = 20.5f + 22.5f * std::pow(s, 0.45f);
            }
            return true;
        };

        std::vector<Vec2> wps = { { 40.f, 200.f }, { 240.f, 200.f } };
        Plan plan = buildPlan(wps, p, q, {});
        assert(plan.valid);
        assert(plan.tunnelSpanCount == 1);

        const auto cutouts = WolfRoadsGen::collectTunnelCutouts(plan, p.widthM, p.tunnelHeightM);
        assert(!cutouts.empty());
        const float outerW = p.widthM + 1.2f + 1.10f;
        for (const auto& box : cutouts)
        {
            assert(box.mSize.mV[1] < outerW); // Box narrower than tunnel outer masonry walls
        }

        // Verify every tunnel sample has >= vaultTopH + 0.80 m cover
        const float minCoverReq = 2.25f + outerW * 0.5f + 0.80f;
        for (const Sample& sp : plan.samples)
        {
            if (sp.kind == SPAN_TUNNEL)
            {
                assert(sp.groundZ - sp.pos.z >= minCoverReq - 0.05f);
            }
        }

        const auto prims = WolfRoadsGen::generatePrims(plan, p, {});
        int portalCount = 0;
        int tunnelRoadbeds = 0;
        int tunnelKerbs = 0;
        const F32 cutoutBoxW = cutouts[0].mSize.mV[1];
        for (const auto& pr : prims)
        {
            if (pr.mName == "Wolf Tunnel Portal") ++portalCount;
            if (pr.mName == "Wolf Tunnel Roadbed")
            {
                ++tunnelRoadbeds;
                assert(pr.mScale.mV[1] >= p.widthM + 2.25f);
                assert(pr.mScale.mV[1] >= cutoutBoxW + 0.5f);
            }
            if (pr.mName == "Wolf Sidewalk Kerb")
            {
                const float dx = pr.mCentre.mV[0] - 140.f;
                if (std::fabs(dx) < 25.f) ++tunnelKerbs;
            }
        }
        // Two portals, each built from 2 side piers + 2 diagonal spandrels + 1 lintel = 10 portal pieces
        assert(portalCount >= 10);
        assert(tunnelRoadbeds >= 1);
        assert(tunnelKerbs >= 2);
        std::printf("[PASS] testSheerCliffTunnelAndSealedPortal: tunnels=%d (len=%.1f m), cutouts=%zu, portalPrims=%d, roadbeds=%d, kerbs=%d\n",
                    plan.tunnelSpanCount, plan.tunnelLengthM, cutouts.size(), portalCount, tunnelRoadbeds, tunnelKerbs);
    }

    void testTunnelTJunctionWallTrimmed()
    {
        // Even in forced MODE_TUNNEL, joining a new road onto an existing tunnel segment must detect TEE & cut Wolf Tunnel Wall open!
        Params p;
        p.mode = MODE_TUNNEL;
        p.style = STYLE_ASPHALT;
        p.widthM = 6.5f;
        p.terraformGround = true;
        p.regionSizeM = 512.f;

        auto q = [](float, float, float& gz, float& wz) -> bool { wz = 20.f; gz = 45.f; return true; };
        ExistingRoadSeg ex;
        ex.a = { 100.f, 200.f, 25.f };
        ex.b = { 200.f, 200.f, 25.f };
        ex.widthM = 6.5f;
        ex.kind = SPAN_TUNNEL;

        std::vector<Vec2> wps = { { 150.f, 140.f }, { 150.f, 198.f } };
        Plan plan = buildPlan(wps, p, q, { ex });
        assert(plan.valid);
        assert(plan.teeJunctionCount == 1);
        std::printf("[PASS] testTunnelTJunctionWallTrimmed: tee=%d\n", plan.teeJunctionCount);

        // Now test existing-style dual case: main tunnel running through an intersecting crossing road at same Z (~45.08)
        std::vector<Vec2> mainWps = { { 100.f, 200.f }, { 200.f, 200.f } };
        ExistingRoadSeg crossEx;
        crossEx.a = { 150.f, 140.f, 45.08f };
        crossEx.b = { 150.f, 260.f, 45.08f };
        crossEx.widthM = 6.5f;
        crossEx.kind = SPAN_TUNNEL;
        Plan mainPlan = buildPlan(mainWps, p, q, { crossEx });
        assert(mainPlan.crossJunctionCount == 1);
        const auto prims = WolfRoadsGen::generatePrims(mainPlan, p, { crossEx });
        for (const auto& pr : prims)
        {
            if (pr.mName == "Wolf Tunnel Wall")
            {
                const float xLo = pr.mCentre.mV[0] - pr.mScale.mV[0] * 0.5f;
                const float xHi = pr.mCentre.mV[0] + pr.mScale.mV[0] * 0.5f;
                // Side tunnel wall must NOT span across the crossing carriageway [150 - 3.25, 150 + 3.25]
                assert(xHi <= 147.0f || xLo >= 153.0f);
            }
        }
        std::printf("[PASS] testTunnelCrossWallTrimmed: wall open across x=[147,153]\n");
    }

    void testWtAtlantic015RealTerrain()
    {
        const char* terrainPath = "/home/paulc/.gemini/antigravity/brain/603f928b-6fbc-484a-908b-6dc7c3d37e3d/scratch/wt_atlantic_015_terrain_yx.f32";
        const char* wpPath = "/home/paulc/.gemini/antigravity/brain/603f928b-6fbc-484a-908b-6dc7c3d37e3d/scratch/wt_atlantic_015_waypoints.txt";

        std::ifstream tf(terrainPath, std::ios::binary);
        assert(tf.good());
        std::vector<float> heightmap(1024u * 1024u);
        tf.read(reinterpret_cast<char*>(heightmap.data()), heightmap.size() * sizeof(float));
        assert(tf.gcount() == (std::streamsize)(heightmap.size() * sizeof(float)));

        std::ifstream wf(wpPath);
        assert(wf.good());
        std::vector<Vec2> wps;
        float x = 0.f, y = 0.f;
        while (wf >> x >> y) wps.emplace_back(x, y);
        assert(wps.size() > 100);

        auto q = [&](float qx, float qy, float& gz, float& wz) -> bool
        {
            wz = 20.f;
            if (qx < 0.f || qy < 0.f || qx > 1024.f || qy > 1024.f) return false;
            float cx = clampf(qx, 0.f, 1023.f);
            float cy = clampf(qy, 0.f, 1023.f);
            int ix = std::min(1022, (int)std::floor(cx));
            int iy = std::min(1022, (int)std::floor(cy));
            float tx = cx - (float)ix;
            float ty = cy - (float)iy;
            float z00 = heightmap[(size_t)iy * 1024u + (size_t)ix];
            float z10 = heightmap[(size_t)iy * 1024u + (size_t)(ix + 1)];
            float z01 = heightmap[(size_t)(iy + 1) * 1024u + (size_t)ix];
            float z11 = heightmap[(size_t)(iy + 1) * 1024u + (size_t)(ix + 1)];
            gz = (z00 * (1.f - tx) + z10 * tx) * (1.f - ty) + (z01 * (1.f - tx) + z11 * tx) * ty;
            return true;
        };

        Params p;
        p.mode = MODE_AUTO;
        p.style = STYLE_ASPHALT;
        p.widthM = 6.5f;
        p.maxGrade = 0.16f;
        p.sidewalks = true;
        p.streetLights = true;
        p.terraformGround = true;
        p.regionSizeM = 1024.f;

        Plan plan = buildPlan(wps, p, q, {});
        assert(plan.valid);

        const auto cutouts = WolfRoadsGen::collectTunnelCutouts(plan, p.widthM, p.tunnelHeightM);
        std::printf("[INFO] WT Atlantic 015 plan: len=%.1f m, ground=%.1f m, bridges=%d (%.1f m), tunnels=%d (%.1f m), cutouts=%zu, tee=%d, cross=%d, maxGrade=%.3f\n",
                    plan.totalLengthM, plan.groundLengthM, plan.bridgeSpanCount, plan.bridgeLengthM,
                    plan.tunnelSpanCount, plan.tunnelLengthM, cutouts.size(), plan.teeJunctionCount, plan.crossJunctionCount,
                    plan.maxObservedGrade);

        for (size_t i = 0; i < plan.segments.size(); ++i)
        {
            const Segment& s = plan.segments[i];
            if (s.kind == SPAN_TUNNEL && (i == 0 || plan.segments[i - 1].kind != SPAN_TUNNEL))
            {
                std::printf("  Tunnel start at (%.1f, %.1f, %.2f)\n", s.a.x, s.a.y, s.a.z);
            }
            if (s.kind == SPAN_TUNNEL && (i + 1 == plan.segments.size() || plan.segments[i + 1].kind != SPAN_TUNNEL))
            {
                std::printf("  Tunnel end   at (%.1f, %.1f, %.2f)\n", s.b.x, s.b.y, s.b.z);
            }
        }
        for (const Junction& j : plan.junctions)
        {
            std::printf("  Junction kind=%d at (%.1f, %.1f, %.2f) hasBridge=%d\n",
                        (int)j.kind, j.pos.x, j.pos.y, j.pos.z, j.hasBridge ? 1 : 0);
        }

        // Assertions against the broken baseline (was 9 tunnels / 1576 m / 118 boxes / blocked loop T):
        assert(plan.tunnelSpanCount <= 1);
        assert(plan.tunnelLengthM <= 120.f);
        assert(cutouts.size() <= 16);
        assert(plan.teeJunctionCount >= 1);

        // Verify loop closure junction area around (335, 521) has ZERO tunnel segments blocking it
        for (const Segment& s : plan.segments)
        {
            const float d = std::hypot(s.a.x - 335.f, s.a.y - 521.f);
            if (d < 20.f) assert(s.kind != SPAN_TUNNEL);
        }

        // Verify zero bridge-to-ground /\ spikes (no adjacent segment pitch reversal > 0.14 rad)
        for (size_t i = 1; i < plan.segments.size(); ++i)
        {
            const Segment& prev = plan.segments[i - 1];
            const Segment& cur = plan.segments[i];
            if (prev.kind != cur.kind && (prev.kind == SPAN_BRIDGE || cur.kind == SPAN_BRIDGE))
            {
                const float dp = std::fabs(cur.pitchRad - prev.pitchRad);
                assert(dp < 0.14f);
            }
        }
        // Verify coplanarity across the fromSelf T-junction plateau around (335.5, 521.0)
        assert(!plan.junctions.empty());
        const Junction& teeJ = plan.junctions.front();
        const auto allPrims = WolfRoadsGen::generatePrims(plan, p, {});
        float maxTeeDz = 0.f;
        for (const auto& pr : allPrims)
        {
            if (pr.mName != "Wolf Road Deck" && pr.mName != "Wolf Bridge Deck" && pr.mName != "Wolf Road Junction") continue;
            const float dJ = std::hypot(pr.mCentre.mV[0] - teeJ.pos.x, pr.mCentre.mV[1] - teeJ.pos.y);
            if (dJ <= 7.5f)
            {
                const float topZ = pr.mCentre.mV[2] + pr.mScale.mV[2] * 0.5f;
                const float dz = std::fabs(topZ - teeJ.pos.z);
                maxTeeDz = std::max(maxTeeDz, dz);
            }
        }
        assert(maxTeeDz <= 0.015f);

        // Verify no bridge parapet/kerb uphill hole from self-clipping (parapets >= 10.5 m from T must match host deck length)
        // and verify cylinder corner posts are emitted cleanly at the two T-junction corners
        int cornerPosts = 0;
        for (const auto& pr : allPrims)
        {
            const float dJ = std::hypot(pr.mCentre.mV[0] - teeJ.pos.x, pr.mCentre.mV[1] - teeJ.pos.y);
            if (pr.mName == "Wolf Bridge Parapet" && pr.mShape == WolfRoadsGen::PrimSpec::SHAPE_CYLINDER && dJ <= 12.0f)
            {
                ++cornerPosts;
            }
            if (pr.mShape != WolfRoadsGen::PrimSpec::SHAPE_BOX || pr.mName != "Wolf Bridge Parapet") continue;
            if (dJ >= 10.5f && dJ <= 22.0f)
            {
                // Must not be broken/shortened by self-clipping against any sibling parapet/deck
                bool hasHostDeck = false;
                for (const auto& dk : allPrims)
                {
                    if (dk.mName != "Wolf Bridge Deck") continue;
                    const float distDk = std::hypot(dk.mCentre.mV[0] - pr.mCentre.mV[0], dk.mCentre.mV[1] - pr.mCentre.mV[1]);
                    if (distDk < 6.0f && std::fabs(pr.mScale.mV[0] - (dk.mScale.mV[0] + 0.08f)) < 0.25f)
                    {
                        hasHostDeck = true;
                        break;
                    }
                }
                assert(hasHostDeck);
            }
        }
        assert(cornerPosts == 2);
        std::printf("[PASS] testWtAtlantic015RealTerrain! maxTeeDz=%.4f m, cornerPosts=%d\n", maxTeeDz, cornerPosts);
    }
}

int main()
{
    testGentleCoastalHills();
    testBridgeToRisingShore();
    testSheerCliffTunnelAndSealedPortal();
    testTunnelTJunctionWallTrimmed();
    testWtAtlantic015RealTerrain();
    std::printf("ALL TESTS PASSED\n");
    return 0;
}
