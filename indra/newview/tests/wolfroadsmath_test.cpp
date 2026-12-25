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

    void testPortalRocksAndEntranceClearance()
    {
        for (EStyle style : { STYLE_ASPHALT, STYLE_SPACE_ROAD })
        {
            Params p;
            p.mode = MODE_AUTO;
            p.style = style;
            p.widthM = 6.5f;
            p.maxGrade = 0.16f;
            p.airAltitudeM = (style == STYLE_SPACE_ROAD) ? 32.5f : 0.f;
            p.terraformGround = true;
            p.regionSizeM = 512.f;

            auto q = [&](float x, float /*y*/, float& gz, float& wz) -> bool
            {
                wz = 20.f;
                if (x < 90.f || x > 210.f) gz = (style == STYLE_SPACE_ROAD) ? 21.f : 17.5f;
                else
                {
                    const float u = (x - 90.f) / 120.f;
                    const float s = std::sin(u * 3.14159265f);
                    gz = 22.f + 26.f * std::pow(s, 0.45f);
                }
                return true;
            };

            std::vector<Vec2> wps = { { 40.f, 200.f }, { 260.f, 200.f } };
            Plan plan = buildPlan(wps, p, q, {});
            assert(plan.valid);
            assert(plan.tunnelSpanCount == 1);

            const Segment* startPortalSeg = nullptr;
            const Segment* endPortalSeg = nullptr;
            for (const Segment& s : plan.segments)
            {
                if (s.tunnelStartPortal) { startPortalSeg = &s; assert(s.portalExtStartM >= 2.0f); }
                if (s.tunnelEndPortal) { endPortalSeg = &s; assert(s.portalExtEndM >= 2.0f); }
            }
            assert(startPortalSeg && endPortalSeg);

            const auto cutouts = WolfRoadsGen::collectTunnelCutouts(plan, p.widthM, p.tunnelHeightM);
            assert(!cutouts.empty());
            const F32 innerW = p.widthM + 1.2f;
            const F32 wallThick = 0.55f;
            const F32 outerW = innerW + wallThick * 2.f;
            const F32 innerR = outerW * 0.5f - wallThick;
            const F32 springZ = 2.4f - 0.15f;

            const auto prims = WolfRoadsGen::generatePrims(plan, p, {});
            int rockCount = 0;
            int apronCount = 0;
            for (const auto& pr : prims)
            {
                if ((pr.mName == "Wolf Tunnel Roadbed" || pr.mName == "Wolf Space Deck") && pr.mScale.mV[1] >= outerW - 0.05f)
                {
                    const F32 dStart = std::hypot(pr.mCentre.mV[0] - startPortalSeg->a.x, pr.mCentre.mV[1] - startPortalSeg->a.y);
                    const F32 dEnd = std::hypot(pr.mCentre.mV[0] - endPortalSeg->b.x, pr.mCentre.mV[1] - endPortalSeg->b.y);
                    if ((dStart < 3.0f || dEnd < 3.0f) && pr.mScale.mV[0] >= 2.0f) ++apronCount;
                }
                if (pr.mName != "Wolf Tunnel Rock" && pr.mName != "Wolf Tunnel Portal") continue;
                if (pr.mName == "Wolf Tunnel Rock") ++rockCount;

                const bool nearStart = (std::hypot(pr.mCentre.mV[0] - startPortalSeg->a.x, pr.mCentre.mV[1] - startPortalSeg->a.y) <
                                        std::hypot(pr.mCentre.mV[0] - endPortalSeg->b.x, pr.mCentre.mV[1] - endPortalSeg->b.y));
                const Segment* refS = nearStart ? startPortalSeg : endPortalSeg;
                const LLVector3 anchor = nearStart
                                             ? LLVector3(refS->a.x, refS->a.y, refS->a.z)
                                             : LLVector3(refS->b.x, refS->b.y, refS->b.z);
                const LLVector3 uYaw(std::cos(refS->yawRad), std::sin(refS->yawRad), 0.f);
                const LLVector3 rYaw(std::sin(refS->yawRad), -std::cos(refS->yawRad), 0.f);

                const LLVector3 ax = LLVector3::x_axis * pr.mRot;
                const LLVector3 ay = LLVector3::y_axis * pr.mRot;
                const LLVector3 az = LLVector3::z_axis * pr.mRot;
                for (int sx : { -1, 1 })
                for (int sy : { -1, 1 })
                for (int sz : { -1, 1 })
                {
                    const LLVector3 corner = pr.mCentre
                                           + ax * (0.5f * sx * pr.mScale.mV[0])
                                           + ay * (0.5f * sy * pr.mScale.mV[1])
                                           + az * (0.5f * sz * pr.mScale.mV[2]);
                    const LLVector3 rel = corner - anchor;
                    const F32 locX = rel * uYaw;
                    const F32 locY = rel * rYaw;
                    const F32 locZ = rel.mV[2];
                    if (std::fabs(locX) <= 3.0f && locZ > 0.02f)
                    {
                        if (locZ <= springZ)
                        {
                            const F32 reqY = (pr.mName == "Wolf Tunnel Rock") ? (innerW * 0.5f + 0.18f) : (innerW * 0.5f - 0.06f);
                            assert(std::fabs(locY) >= reqY);
                        }
                        else if (std::fabs(locY) < innerW * 0.5f - 0.06f)
                        {
                            assert(std::hypot(locY, locZ - springZ) >= innerR + 0.10f);
                        }
                    }
                }
            }
            assert(rockCount == 22);
            assert(apronCount >= 2);
            std::printf("[PASS] testPortalRocksAndEntranceClearance (style=%d): rocks=%d aprons=%d\n", (int)style, rockCount, apronCount);
        }
    }

    void testCurvedSpaceTunnelAndNotchMerge()
    {
        Params p;
        p.mode = MODE_AUTO;
        p.style = STYLE_SPACE_ROAD;
        p.widthM = 6.5f;
        p.maxGrade = 0.16f;
        p.airAltitudeM = 32.5f;
        p.sidewalks = true;
        p.streetLights = true;
        p.terraformGround = true;
        p.regionSizeM = 1024.f;

        // Mountain across x in [145..320] with a 6.5 m centerline gully at [218..224] plus a crisp curve inside the bore
        auto q = [](float x, float y, float& gz, float& wz) -> bool
        {
            wz = 20.f;
            gz = 21.0f;
            if (x >= 145.f && x <= 290.f)
            {
                const float u = (x - 145.f) / 145.f;
                const float s = std::sin(u * 3.14159265f);
                gz = 24.f + 24.f * std::pow(s, 0.45f);
                if (x >= 218.f && x <= 224.f && std::fabs(y - 315.f) < 3.0f)
                {
                    gz = 29.4f;
                }
            }
            // Exit cliff flank encroaching from the right just past tunnel exit around x in [296..340]
            if (x >= 296.f && x <= 340.f)
            {
                const float yRoad = 285.f - 0.55f * (x - 296.f);
                const float yEdge = yRoad - 2.5f;
                if (y <= yEdge + 6.f)
                {
                    gz = std::max(gz, 36.3f - 1.2f * std::max(0.f, y - yEdge));
                }
            }
            return true;
        };

        std::vector<Vec2> wps = {
            {  95.f, 255.f },
            { 140.f, 290.f },
            { 185.f, 315.f },
            { 222.f, 315.f },
            { 255.f, 310.f },
            { 295.f, 286.f },
            { 338.f, 262.f }
        };

        Plan plan = buildPlan(wps, p, q, {});
        assert(plan.valid);
        assert(plan.tunnelSpanCount == 1); // Continuous single tunnel across narrow centerline notch

        bool anyCliffCut = false;
        for (const Segment& s : plan.segments)
        {
            if (s.kind == SPAN_BRIDGE && s.needsCliffCut) anyCliffCut = true;
        }
        assert(anyCliffCut);

        const auto prims = WolfRoadsGen::generatePrims(plan, p, {});
        const F32 outerW = p.widthM + 2.30f;
        int tunnelFloorPies = 0;
        for (const auto& pr : prims)
        {
            if (pr.mName == "Wolf Space Junction" && pr.mShape == WolfRoadsGen::PrimSpec::SHAPE_DISC_SECTOR && pr.mScale.mV[0] >= outerW - 0.05f)
            {
                ++tunnelFloorPies;
            }
            if (pr.mName == "Wolf Space Edge")
            {
                // Ensure every interior-tunnel Space Edge cylinder sits at halfW + 0.04 (clear of Wolf Tunnel Wall at [3.85, 4.40])
                for (const Segment& s : plan.segments)
                {
                    if (s.kind != SPAN_TUNNEL) continue;
                    const Vec2 ab(s.b.x - s.a.x, s.b.y - s.a.y);
                    const float l2 = ab.lenSq();
                    if (l2 < 1e-4f) continue;
                    const float tRaw = ((pr.mCentre.mV[0] - s.a.x) * ab.x + (pr.mCentre.mV[1] - s.a.y) * ab.y) / l2;
                    if (tRaw > 0.05f && tRaw < 0.95f)
                    {
                        const Vec2 cp(s.a.x + tRaw * ab.x, s.a.y + tRaw * ab.y);
                        const float latD = std::hypot(pr.mCentre.mV[0] - cp.x, pr.mCentre.mV[1] - cp.y);
                        if (latD < outerW * 0.5f)
                        {
                            assert(latD <= p.widthM * 0.5f + 0.18f);
                        }
                    }
                }
            }
        }
        assert(tunnelFloorPies >= 1);

        // Verify every curved tunnel carriageway sample [-(widthM*0.5 - 0.05), +(widthM*0.5 - 0.05)] lies inside at least one cutout box
        const auto cutouts = WolfRoadsGen::collectTunnelCutouts(plan, p.widthM, p.tunnelHeightM);
        assert(!cutouts.empty());
        const float testLat = p.widthM * 0.5f - 0.05f;
        for (const Sample& sp : plan.samples)
        {
            if (sp.kind != SPAN_TUNNEL) continue;
            const Vec2 rXY(sp.dir.y, -sp.dir.x);
            for (float sgn : { -1.f, 0.f, 1.f })
            {
                const float px = sp.pos.x + rXY.x * (sgn * testLat);
                const float py = sp.pos.y + rXY.y * (sgn * testLat);
                bool insideAny = false;
                for (const auto& box : cutouts)
                {
                    const float yr = box.mYawDeg * 0.0174532925f;
                    const float c = std::cos(yr), sn = std::sin(yr);
                    const float dx = px - box.mCentre.mV[0];
                    const float dy = py - box.mCentre.mV[1];
                    const float lx = dx * c + dy * sn;
                    const float ly = -dx * sn + dy * c;
                    if (std::fabs(lx) <= box.mSize.mV[0] * 0.5f + 0.02f && std::fabs(ly) <= box.mSize.mV[1] * 0.5f + 0.02f)
                    {
                        insideAny = true;
                        break;
                    }
                }
                assert(insideAny);
            }
        }
        std::printf("[PASS] testCurvedSpaceTunnelAndNotchMerge: floorPies=%d, cutouts=%zu\n", tunnelFloorPies, cutouts.size());
    }

    void testNonCollidingRoadMarkings()
    {
        auto flatQ = [](float, float, float& gz, float& wz) -> bool { wz = 18.f; gz = 20.f; return true; };

        // 1. Asphalt road intersecting an existing road (creates dashed center stripes AND junction stop bars)
        {
            Params p;
            p.mode = MODE_GROUND;
            p.style = STYLE_ASPHALT;
            p.widthM = 6.5f;
            p.sidewalks = true;
            p.streetLights = true;
            p.regionSizeM = 256.f;

            ExistingRoadSeg ex;
            ex.a = { 128.f, 40.f, 20.f };
            ex.b = { 128.f, 200.f, 20.f };
            ex.widthM = 6.5f;
            ex.kind = SPAN_GROUND;

            Plan plan = buildPlan({ { 40.f, 120.f }, { 216.f, 120.f } }, p, flatQ, { ex });
            assert(plan.valid && plan.crossJunctionCount == 1);
            const auto prims = WolfRoadsGen::generatePrims(plan, p, { ex });
            int markings = 0, stopBars = 0, decks = 0, junctions = 0, kerbs = 0, poles = 0;
            for (const auto& pr : prims)
            {
                if (pr.mName == "Wolf Road Marking")
                {
                    assert(pr.mNonColliding);
                    ++markings;
                    if (pr.mScale.mV[0] < 0.5f && pr.mScale.mV[1] > 4.f) ++stopBars;
                }
                else if (pr.mName == "Wolf Road Deck") { assert(!pr.mNonColliding); ++decks; }
                else if (pr.mName == "Wolf Road Junction") { assert(!pr.mNonColliding); ++junctions; }
                else if (pr.mName == "Wolf Sidewalk Kerb") { assert(!pr.mNonColliding); ++kerbs; }
                else if (pr.mName == "Wolf Streetlamp Pole") { assert(!pr.mNonColliding); ++poles; }
                else if (pr.mName == "Wolf Bridge Parapet" || pr.mName == "Wolf Tunnel Wall" || pr.mName == "Wolf Tunnel Portal")
                {
                    assert(!pr.mNonColliding);
                }
            }
            assert(markings > stopBars && stopBars >= 2 && decks >= 1 && kerbs >= 1 && poles >= 1);
            (void)junctions;

            // Also verify tee junction stop bar and bridge parapet / tunnel walls remain solid
            Plan teePlan = buildPlan({ { 128.f, 120.f }, { 216.f, 120.f } }, p, flatQ, { ex });
            assert(teePlan.valid && teePlan.teeJunctionCount == 1);
            const auto teePrims = WolfRoadsGen::generatePrims(teePlan, p, { ex });
            int teeStopBars = 0;
            for (const auto& pr : teePrims)
            {
                if (pr.mName == "Wolf Road Marking")
                {
                    assert(pr.mNonColliding);
                    if (pr.mScale.mV[0] < 0.5f && pr.mScale.mV[1] > 4.f) ++teeStopBars;
                }
            }
            assert(teeStopBars >= 1);

            p.mode = MODE_BRIDGE;
            Plan brPlan = buildPlan({ { 40.f, 60.f }, { 120.f, 60.f } }, p, flatQ, {});
            const auto brPrims = WolfRoadsGen::generatePrims(brPlan, p, {});
            int parapets = 0;
            for (const auto& pr : brPrims)
            {
                if (pr.mName == "Wolf Bridge Parapet") { assert(!pr.mNonColliding); ++parapets; }
                if (pr.mName == "Wolf Road Marking") assert(pr.mNonColliding);
            }
            assert(parapets >= 2);

            p.mode = MODE_TUNNEL;
            auto hillQ = [](float, float, float& gz, float& wz) -> bool { wz = 18.f; gz = 45.f; return true; };
            Plan tunPlan = buildPlan({ { 40.f, 60.f }, { 120.f, 60.f } }, p, hillQ, {});
            const auto tunPrims = WolfRoadsGen::generatePrims(tunPlan, p, {});
            int tunWalls = 0, tunPortals = 0;
            for (const auto& pr : tunPrims)
            {
                if (pr.mName == "Wolf Tunnel Wall") { assert(!pr.mNonColliding); ++tunWalls; }
                if (pr.mName == "Wolf Tunnel Portal") { assert(!pr.mNonColliding); ++tunPortals; }
                if (pr.mName == "Wolf Road Marking") assert(pr.mNonColliding);
            }
            assert(tunWalls >= 2 && tunPortals >= 2);
        }

        // 2. Space road: Wolf Space Guide is non-colliding; Deck, Junction, and Space Edge stay solid
        {
            Params p;
            p.mode = MODE_GROUND;
            p.style = STYLE_SPACE_ROAD;
            p.widthM = 6.5f;
            p.sidewalks = true;
            p.regionSizeM = 256.f;

            Plan plan = buildPlan({ { 40.f, 80.f }, { 80.f, 80.f }, { 80.f, 120.f } }, p, flatQ, {});
            assert(plan.valid);
            const auto prims = WolfRoadsGen::generatePrims(plan, p, {});
            int guides = 0, decks = 0, junctions = 0, edges = 0;
            for (const auto& pr : prims)
            {
                if (pr.mName == "Wolf Space Guide") { assert(pr.mNonColliding); ++guides; }
                else if (pr.mName == "Wolf Space Deck") { assert(!pr.mNonColliding); ++decks; }
                else if (pr.mName == "Wolf Space Junction") { assert(!pr.mNonColliding); ++junctions; }
                else if (pr.mName == "Wolf Space Edge") { assert(!pr.mNonColliding); ++edges; }
            }
            std::printf("  [INFO] space road prims: guides=%d decks=%d junctions=%d edges=%d\n", guides, decks, junctions, edges);
            assert(guides >= 1 && decks >= 1 && junctions >= 1 && edges >= 1);
        }

        // 3. Farm track: Wolf Track Crown and Verge are non-colliding; Deck and Junction stay solid
        {
            Params p;
            p.mode = MODE_GROUND;
            p.style = STYLE_FARM_TRACK;
            p.widthM = 6.0f;
            p.sidewalks = false;
            p.regionSizeM = 256.f;

            Plan plan = buildPlan({ { 40.f, 80.f }, { 80.f, 80.f }, { 80.f, 120.f } }, p, flatQ, {});
            assert(plan.valid);
            const auto prims = WolfRoadsGen::generatePrims(plan, p, {});
            int crowns = 0, verges = 0, decks = 0, junctions = 0;
            for (const auto& pr : prims)
            {
                if (pr.mName == "Wolf Track Crown") { assert(pr.mNonColliding); ++crowns; }
                else if (pr.mName == "Wolf Track Verge") { assert(pr.mNonColliding); ++verges; }
                else if (pr.mName == "Wolf Road Deck") { assert(!pr.mNonColliding); ++decks; }
                else if (pr.mName == "Wolf Road Junction") { assert(!pr.mNonColliding); ++junctions; }
            }
            std::printf("  [INFO] farm track prims: crowns=%d verges=%d decks=%d junctions=%d\n", crowns, verges, decks, junctions);
            assert(crowns >= 1 && verges >= 1 && decks >= 1 && junctions >= 1);
        }

        std::printf("[PASS] testNonCollidingRoadMarkings\n");
    }
}

int main()
{
    if (!WolfRoadsMath::available())
    {
        Params p;
        auto q = [](float, float, float& gz, float& wz) { gz = 20.f; wz = 18.f; return true; };
        Plan pl = buildPlan({ { 10.f, 10.f }, { 50.f, 10.f } }, p, q, {});
        assert(!pl.valid && !pl.error.empty());
        std::printf("[PASS] wolfroadsmath: absent-WolfCore fallback check passed (%s)\n", pl.error.c_str());
        return 0;
    }
    testGentleCoastalHills();
    testBridgeToRisingShore();
    testSheerCliffTunnelAndSealedPortal();
    testTunnelTJunctionWallTrimmed();
    testWtAtlantic015RealTerrain();
    testPortalRocksAndEntranceClearance();
    testCurvedSpaceTunnelAndNotchMerge();
    testNonCollidingRoadMarkings();
    std::printf("ALL TESTS PASSED\n");
    return 0;
}
