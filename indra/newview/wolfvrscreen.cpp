/**
 * @file wolfvrscreen.cpp
 * @brief WolfViewer VR in the headset browser, big-screen mode. See wolfvrscreen.h.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * WolfViewer — Wolf Territories Grid
 * Copyright (C) 2026 IntelligentWolf Ltd.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include "wolfvrscreen.h"
#include "wolfrecorder.h"   // [W111 VIDEO 2026-11-24/] WolfRecorder::wantsWholeWindow (the Vulkan composite)

#include "llagent.h"
#include "llagentcamera.h"
#include "llfocusmgr.h"
#include "llfloater.h"
#include "lltoast.h"
#include "llviewershadermgr.h"
#include "llrender2dutils.h"
#include "llrootview.h"
#include "llviewermenu.h"
#include <algorithm>
#include <map>   // [VR SPEED 2026-11-05] subPart()
#include <functional>
#include "llappviewer.h"
#include "lldir.h"
#include "llimagepng.h"
#include "lltoolbarview.h"
#include "lltoolmgr.h"
#include "lltoolpie.h"

#include "llrendertarget.h"
#include "llgl.h"
#include "llglheaders.h"
#include "llkeyboard.h"
#include "llstring.h"
#include "lltimer.h"
#include "llstartup.h"
#include "llviewercamera.h"
#include "llviewercontrol.h"
#include "llviewerdisplay.h"
#include "llviewerjoystick.h"   // [VR CAMERA ON ENTRY 2026-11-13] resetCameraForVR: the flycam
#include "llfloatercamera.h"    // [VR CAMERA ON ENTRY 2026-11-13] resetCameraForVR: the free camera
#include "llcriticaldamp.h"     // [VR CAMERA ON ENTRY 2026-11-13] resetCameraForVR: LLSmoothInterpolation, as resetView
#include "llhudobject.h"        // [VR NAME TAGS 2026-11-13] drawHudObjectsInEye: LLHUDObject::renderAll
#include "llhudnametag.h"       // [VR NAME TAGS 2026-11-13] the name tags counted for the log
#include <glm/gtc/matrix_transform.hpp>   // [VR NAME TAGS] glm::project: the own tag's place, for the log
#include <glm/gtc/type_ptr.hpp>
#include "llvoavatarself.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "wolfvrstream.h"
#include "wolfvrui.h"
#include "pipeline.h"
#include "wolfvkbridge.h"   // [VR BIG SCREEN VULKAN 2026-11-09] WolfVkBridge::isActive
#include "wolfvknative.h"   // [NATIVE VULKAN VR] Native Vulkan capture & layer readback
#include "llframetimer.h"

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

extern bool gSnapshot;       // llviewerdisplay.cpp:190
extern bool gCubeSnapshot;   // llviewerdisplay.cpp:191
extern bool gDisplaySwapBuffers;   // llviewerdisplay.cpp:138 - swap() shows the frame only when true
extern bool gDepthDirty;           // llviewerdisplay.cpp:186
extern bool gResizeScreenTexture;  // llviewerdisplay.cpp:187 - display() reallocates the pipeline's targets when set
void render_hud_attachments();     // llviewerdisplay.cpp:209 (defined there, not in its header)
void render_ui_2d();               // llviewerdisplay.cpp:211
extern F32 gWolfLodBias;           // [VR TEXTURE BIAS 2026-11-07/] llimagegl.cpp (GL_TEXTURE_LOD_BIAS on mipmapped images)

namespace
{
    constexpr int kSlots = 3;   // pixel buffers in flight: read into one, collect the one from two frames ago

    struct Capture
    {
        GLuint fbo = 0, tex = 0;
        GLuint pbo[kSlots] = {0, 0, 0};
        GLsync fence[kSlots] = {nullptr, nullptr, nullptr};
        F64 issued[kSlots] = {0, 0, 0};
        U64 order[kSlots] = {0, 0, 0};   // [VR READBACK] the order the reads were issued in (newest = largest)
        U64 issues = 0;
        wolfvr::HeadPose pose[kSlots];   // 3D mode: the head pose each picture was drawn for
        U32 w = 0, h = 0;          // picture size
        int next = 0;
        std::vector<uint8_t> buf;  // handed to the stream; comes back as the stream's spare buffer
        // where the window sits in the picture (letterbox), top-row-first picture pixels: [x0, x1) x [y0, y1)
        S32 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        S32 win_w = 0, win_h = 0;
        F64 last = 0;
        bool world = false;        // the GL/Vulkan objects are set up for 3D mode (square window crop) or big screen
        bool vk_ready = false;     // Native Vulkan capture targets/buffers are ready
        bool eye0 = false;         // [VR STEREO] this frame's left eye is in the left half; the right eye reads it back
        // [VR DEPTH 2026-11-04] the eyes' depth, 1/8 of the picture each way: blitted from the scene's own depth buffer
        // (LLPipeline mRT->deferredScreen, GL_DEPTH_COMPONENT24) into a renderbuffer of the same format (a depth blit
        // needs matching formats and GL_NEAREST: glBlitFramebuffer, OpenGL 4.6 core 18.3.1), read back like the colour
        GLuint dfbo = 0, drb = 0;
        GLuint dpbo[kSlots] = {0, 0, 0};
        F32 znear[kSlots] = {0, 0, 0}, zfar[kSlots] = {0, 0, 0};
        bool has_depth[kSlots] = {false, false, false};
        U32 dw = 0, dh = 0;
        bool depth_ok = false;     // the first blit worked (checked once)
        bool depth_checked = false;
        GLenum dfmt = 0;               // [VR DEPTH FORMAT 2026-11-09] drb's format, and the scene depth it was matched to
        GLuint dsrc = 0;
        U32 dsrc_w = 0, dsrc_h = 0;
        std::vector<float> dbuf;
    };
    Capture gCap;
    bool captureReady() { return gGLManager.mIsNativeVulkan ? gCap.vk_ready : (gCap.fbo != 0); }

    // [VR BIG SCREEN VULKAN 2026-11-09] Big Screen in Vulkan mode (docs/VULKAN_BACKEND.md 8.2i, 8.2p). There the window's
    // picture is not in GL's back buffer at swap: WolfVkBridge::captureWorld blits the finished world into the shared
    // world layer and clears the back buffer to (0,0,0,0), GL draws the HUD and UI onto that, and Vulkan composites
    // world + UI into the swapchain (wolfvk/compositeF.glsl: out = ui.rgb + world.rgb * (1 - ui.a); the UI is drawn
    // with BT_ALPHA onto a cleared buffer, so it is premultiplied). The reverted 11-08 attempt changed the hand-over
    // itself; this one never touches the shared layers or their semaphores: GL keeps its OWN copy of the world
    // (keepWorldForBigScreen, before the clear) and, at swap, rebuilds the same composite in GL from that copy and the
    // back buffer (the UI), then the usual Big Screen copy reads that instead of the back buffer. The textures follow
    // the window's size every frame, so a resize needs nothing else. Only while Big Screen streams in Vulkan mode.
    // Not reproduced: the debug views WolfVulkanDebugTint / WolfVulkanShowSceneOnly and the debug overlay
    // WolfVulkanOverlayFullbright (off by default), which draw in Vulkan only.
    struct VkBigScreen
    {
        GLuint world_tex = 0, world_fbo = 0, ui_tex = 0, ui_fbo = 0, out_tex = 0, out_fbo = 0;
        GLuint prog = 0, vao = 0;
        GLint loc_world = -1, loc_ui = -1;
        S32 w = 0, h = 0;
        U32 kept_frame = 0;
        bool kept = false;
        U32 composed_frame = 0;    // [W111 VIDEO 2026-11-24] out_fbo already holds this frame's composite (recorder + Big Screen)
        bool composed = false;
        bool failed = false;       // the program would not build: Big Screen in Vulkan mode stays UI-only, said once
    };
    VkBigScreen gVkBig;

    // [VR MOVE 2026-11-03] Paul: "left controller must move him". The headset's left stick, held now, and jump/fly
    // up/down held, applied every frame like held movement keys (llviewerinput.cpp agent_push_forwardbackward:
    // gAgent.moveAt each frame while the key is down). A stick that has not been heard from for a second (the
    // headset slept or the network dropped) counts as let go, so the avatar never walks off on its own.
    struct Stick { F32 x = 0, y = 0; S32 lift = 0; F64 heard = 0; bool ran = false; };
    Stick gStick;
    constexpr F32 kDead = 0.25f;   // WolfStorm input_manager.js _vrLocomotionFlags DEAD
    constexpr F32 kRun = 0.9f;     // pushed (nearly) all the way: run, as double-tap-and-hold does

    // [VR 3D] the head pose the camera was turned to for this frame, and the view to give back afterwards
    wolfvr::HeadPose gFramePose;
    bool gCameraOverridden = false;
    // [VR CAMERA ON EXIT 2026-11-13] the Camera Controls window was used for the headset's view this 3D session. Its
    // sticks also unlock the DESKTOP camera's focus as they are pressed (LLJoystickCameraRotate / LLJoystickCameraTrack
    // call gAgentCamera.unlockView, lljoystickbutton.cpp:762-793, 958-959) although the headset takes their movement,
    // so leaving 3D Mode puts that focus back on the avatar (pumpInput) - seen in the e2e run of 2026-11-13 08:57Z.
    bool gViewMovedThisSession = false;
    F64 gHudSince = 0.0;       // [VR NAME TAGS 2026-11-13] when this 3D session's head camera began
    bool gHudLogged = false;   // [VR NAME TAGS] its one log line written
    F32 gSavedView = 0.f;

    // [VR STEREO 2026-11-04] Which eye display() is drawing: -1 one view (mono / big screen), 0 left, 1 right. Both
    // eyes are drawn from ONE head pose (taken for the left eye), each from its own position: the head centre the
    // avatar's eyes (gMap.base) plus that eye's offset from the headset, turned with the head.
    S32 gEye = -1;
    bool gPaused = false;       // [VR LEAN] the desktop window is not drawn this frame (displayFrame)
    bool gDebugStats = false;   // [VR LEAN] WolfVRDebugStats, read once (the first frame)
    // frame-time numbers for the log (and Paul's report): display() time per frame, mono vs stereo
    struct FrameTimes { F64 sum = 0, eye0 = 0; U32 n = 0; F64 since = 0; bool stereo = false; };
    FrameTimes gTimes;
    // [VR FRAME PARTS 2026-11-05] Paul's ultra session (2026-11-05 07:40Z, Quest 3): 12 pictures a second while the
    // page's stages said the eyes took ~30 + ~19 ms - about 35 ms of every frame was somewhere else, and the emulator on
    // the same laptop, at the same region and settings, drew 32 a second. Where the rest of HIS frames goes cannot be
    // read from his log, so the viewer now says it, once every 30 s while a headset is in VR 3D Mode (a summary, no
    // per-frame logging): the main thread's time per frame in the idle loop (messages, objects, input), each eye's
    // display(), the HUD layer's extra drawing (inside the right eye), the reflection probes' update after the frame,
    // and the rest; and how far behind the CPU the GPU finished each frame (a GL timestamp at the end of the eyes,
    // against the CPU's clock): near 0 = the GPU waits for the CPU, a large lag = the GPU is the limit.
    struct FrameParts
    {
        F64 since = 0, last_frame = 0, part_t0[2] = {0, 0};
        F64 period = 0, idle = 0, eye0 = 0, eye1 = 0, layer = 0, probes = 0;
        std::map<const char*, F64> sub, sub_t0;   // [VR SPEED 2026-11-05] subPart(): ms per name, and open starts
        U32 n = 0;
        // GPU lag ring: a timestamp query per frame, read when the GPU has it (never waited for)
        static constexpr int kQ = 8;
        GLuint q[kQ] = {0};
        F64 q_cpu[kQ] = {0}, q_off[kQ] = {0};
        bool q_live[kQ] = {false};
        int q_next = 0;
        std::vector<F32> lag;
    };
    FrameParts gParts;
    // [VR RENDER SIZE 2026-11-04] Measured (e2e_stages.mjs, The Caribbean): each eye was drawn across the whole world view
    // of the window (2522 x 1300 here, 3.3 million pixels) and then squeezed into a 1152 px square eye; drawing at half
    // the size took the eyes from 14.3 / 13.6 to 11.0 / 10.1 ms, so the GPU's share is real. Now, while the headset is
    // in VR 3D Mode, the world's area for the frame is a square the eye's own size (at most the window's height): the
    // same pixels the headset gets, sharper than the squeeze, at 40 % of the cost in pixels. The pipeline's targets
    // follow it (gResizeScreenTexture, once when it starts or changes); the real area is given back after each frame,
    // so the desktop's UI, picks and the pointer never see it.
    // [VR EYE OFFSCREEN 2026-11-07] Paul's Quest 3 3D Mode "feels flat even standing still": the eye's square was capped
    // by the window (2522 x 1520 window, ~1300-1520 px world view) and then stretched to the picture's 1728 px with a
    // linear blit, so the fine texture detail that makes stereo read as solid was never drawn. `offscreen`: the eye is
    // drawn into gEyeTarget at the picture's own eye size instead, whatever the window's size (the world view is then
    // a square at the origin, as LLViewerWindow's 360 snapshot draws a whole display() into its own bound target,
    // llviewerwindow.cpp scratch_space); the pipeline's targets follow it as before (LLPipeline::resizeScreenTexture
    // reads the world view's size), and the capture copies it 1:1.
    struct EyeRect { bool active = false; bool offscreen = false; LLRect real, over; };
    EyeRect gEyeRect;
    void useEyeRect(bool on)
    {
        if (!gViewerWindow) return;
        if (on) gViewerWindow->wolfVRSetWorldViewRaw(gEyeRect.over);
        else if (gEyeRect.active) gViewerWindow->wolfVRSetWorldViewRaw(gEyeRect.real);
    }
    LLRenderTarget gEyeTarget;       // [VR EYE OFFSCREEN] the eye's own picture, RGBA8 + depth like the window's back buffer
    bool gEyeBound = false;          // gEyeTarget is bound for this eye's display() (bindEyeTarget .. unbindEyeTarget)
    bool gEyeTargetFailed = false;   // refused once (driver limit or memory): the window-sized path from then on
    // An eye target of side x side, made (or remade) when the size changes; false = draw in the window as before.
    bool eyeTargetFor(S32 side)
    {
        if (gEyeTargetFailed) return false;
        if (gEyeTarget.isComplete() && (S32)gEyeTarget.getWidth() == side && (S32)gEyeTarget.getHeight() == side) return true;
        gEyeTarget.release();
        GLint dims[2] = {0, 0};
        if (gGLManager.mIsNativeVulkan)
        {
            dims[0] = dims[1] = (GLint)WolfVkNative::maxViewportDimension();
        }
        else
        {
            glGetIntegerv(GL_MAX_VIEWPORT_DIMS, dims);
        }
        if (side > dims[0] || side > dims[1] || side > gGLManager.mGLMaxTextureSize ||
            !gEyeTarget.allocate((U32)side, (U32)side, GL_RGBA8, true))
        {
            gEyeTarget.release();
            gEyeTargetFailed = true;
            LL_WARNS("WolfVR") << "VR eye: could not make a " << side << " px eye target (viewport limit " << dims[0] << "x"
                               << dims[1] << ", texture limit " << gGLManager.mGLMaxTextureSize
                               << "); the eyes are drawn in the window" << LL_ENDL;
            return false;
        }
        return true;
    }
    void bindEyeTarget()
    {
        if (!gEyeRect.active || !gEyeRect.offscreen || gEyeBound || !gEyeTarget.isComplete() || gEyeTarget.isBoundInStack()) return;
        gEyeTarget.bindTarget();
        gEyeBound = true;
    }
    // After the capture (captureWorld), or after a display() that returned before reaching it. Flushed only while it is
    // the innermost bound target (LLRenderTarget::flush pops exactly one level of the target stack).
    void unbindEyeTarget()
    {
        if (!gEyeBound) return;
        gEyeBound = false;
        if (LLRenderTarget::getCurrentBoundTarget() == &gEyeTarget)
        {
            gEyeTarget.flush();
            return;
        }
        static bool s_warned = false;
        if (!s_warned)
        {
            s_warned = true;
            LL_WARNS("WolfVR") << "VR eye: another target was still bound over the eye's at the end of its pass" << LL_ENDL;
        }
    }
    // [VR STAGES 2026-11-04] this frame's start and the end of its left eye (wolfvr::clockMs), put on the picture
    struct Stamp { double frame = 0, eye0 = 0; };
    Stamp gStamp;

    // [VR 3D FIX 2026-11-04] Paul after the Quest 3 test: "It still doesn't feel 3D when I'm in 3D mode". Three causes,
    // all fixed here: (1) the eyes were placed around the THIRD-PERSON camera, metres behind the avatar, so the near
    // world was never near; now the view is first person, at the avatar's eyes (the point the mouselook camera uses,
    // LLAgentCamera::calcCameraPositionTargetGlobal CAMERA_MODE_MOUSELOOK: the render position plus LLVOAvatar
    // mHeadOffset, the smoothed eye point updateHeadOffset keeps), plus the headset's own lean (motion parallax);
    // (2) each eye was one symmetric square view; now each eye is drawn for its own off-axis frustum, the tangents of
    // its XRView.projectionMatrix edges (the page sends them, "pt"), the way the headset itself would; (3) the whole
    // world view of the window is used for the eye, not its centre square, so more of the render reaches the headset.
    struct HeadMap
    {
        bool valid = false;
        LLVector3 base;              // the head centre this frame (agent coordinates)
        LLVector3 fwd, left, up;     // the avatar's heading frame (Z up): WebXR -Z maps to fwd, -X to left, +Y to up
        F32 q[4] = {0, 0, 0, 1};     // the head orientation this frame was drawn with (WebXR)
        F32 p[3] = {0, 0, 0};        // the head position in the page's reference space, and whether it was sent
        bool has_p = false;
        F32 view = 1.f;              // the camera's vertical field of view after the frame (radians), for picking
    };
    HeadMap gMap;
    // the headset position where leaning is measured from (re-centred on a new mode, a sit / stand, or a big step)
    struct Lean { bool set = false; F32 p0[3] = {0, 0, 0}; S32 sit = -1; };
    Lean gLean;
    constexpr F32 kLeanMax = 0.5f;      // metres: further than this is walking about the room, not leaning
    // this eye's off-axis window as a scale and offset of the symmetric projection (LLViewerCamera::setPerspective)
    struct EyeCrop { bool on = false; F32 ax = 1, bx = 0, ay = 1, by = 0; F32 zn = 0, zf = 0; };   // + the depth range drawn with
    EyeCrop gCrop;

    // rotate v by the unit quaternion q (WebXR) and map it to the viewer's axes of `m`:
    // v' = v + 2w (u x v) + 2 u x (u x v), u = (x, y, z); then (x, y, z) -> -z fwd, -x left, +y up
    LLVector3 headToAgent(const HeadMap& m, F32 vx, F32 vy, F32 vz)
    {
        const F32 qx = m.q[0], qy = m.q[1], qz = m.q[2], qw = m.q[3];
        const F32 cx = qy * vz - qz * vy, cy = qz * vx - qx * vz, cz = qx * vy - qy * vx;
        const F32 ccx = qy * cz - qz * cy, ccy = qz * cx - qx * cz, ccz = qx * cy - qy * cx;
        const F32 rx = vx + 2.f * (qw * cx + ccx), ry = vy + 2.f * (qw * cy + ccy), rz = vz + 2.f * (qw * cz + ccz);
        return m.fwd * (-rz) + m.left * (-rx) + m.up * ry;
    }
    // a direction in the page's reference space (no head rotation) to the viewer's axes
    LLVector3 refToAgent(const HeadMap& m, F32 vx, F32 vy, F32 vz) { return m.fwd * (-vz) + m.left * (-vx) + m.up * vy; }

    // The avatar's eyes (agent coordinates), as the mouselook camera places itself (see above). Forward and up from the
    // avatar's centre (mHeadOffset X and Z; its Y is one eye's, "since we only care about Z, just grab one of the
    // eyes", LLVOAvatar::updateHeadOffset), so the view is between the eyes. Seated on an object: through the seat's
    // render matrix, as mouselook does. No avatar: the agent camera.
    LLVector3 avatarEyes()
    {
        if (!isAgentAvatarValid() || gAgentAvatarp->mDrawable.isNull()) return LLViewerCamera::getInstance()->getOrigin();
        LLVector3 off(gAgentAvatarp->mHeadOffset.mV[VX], 0.f, gAgentAvatarp->mHeadOffset.mV[VZ]);
        if (gAgentAvatarp->isSitting() && gAgentAvatarp->getParent())
        {
            const LLMatrix4& mat = ((LLViewerObject*)gAgentAvatarp->getParent())->getRenderMatrix();
            return (gAgentAvatarp->getPosition() + off * gAgentAvatarp->getRotation()) * mat;
        }
        F32 fixup = 0.f;
        if (gAgentAvatarp->hasPelvisFixup(fixup) && !gAgentAvatarp->isSitting()) off.mV[VZ] -= fixup;
        return gAgentAvatarp->getRenderPosition() + off * gAgentAvatarp->getRenderRotation();
    }

    // This frame's head: the avatar's heading (yaw only - the head's own turn is added by the pose), its eyes, and the
    // headset's lean from where it was when 3D Mode started (a sit, a stand or a step of more than 1 m re-centres it).
    // [VR VIEW 2026-11-04] The rig's heading, as WolfStorm's (render_manager.js _placeVrRig "THE RIG'S YAW"): taken
    // from the avatar's facing when the headset enters VR and after a teleport, and turned ONLY by the right stick's
    // comfort turn (applyEvents TURN). Never chasing the avatar: whatever else turns it (a ship, a script, the desktop)
    // must not swing the world round the resident - uncommanded rotation is the classic nausea trigger.
    // [VR VEHICLE 2026-11-04] Paul: "when in vr joysticks should control the vehicle if i am sat on one". Seated on an
    // object (a plane, car, ship: the avatar has a parent), the rig is the VEHICLE's: its heading follows the seat's
    // facing every frame, as the cockpit of any VR driving or flying game does, plus whatever the right stick's
    // comfort turn adds (vehOff, a look to the side that stays until the resident stands up). The resident commands
    // the vehicle's turns with the left stick (pumpInput), so this is not the uncommanded rotation the note above means.
    struct Rig { bool set = false; LLVector3 fwd = LLVector3::x_axis; LLVector3 at; bool vehicle = false; F32 vehOff = 0.f; };
    Rig gRig;

    // [VR CAMERA CONTROLS 2026-11-07] Paul: "the camera controls dont work in vr" ... "if 3 was working then 1 and 2 would
    // not be such a problem" (seated in a train coach the headset view was in the roof). The head camera is placed by
    // buildMap from the avatar's eyes alone, so the Camera Controls window (orbit, pan, zoom, presets), which moves only
    // the desktop camera (LLAgentCamera::updateCamera), changed nothing in the headset. In VR 3D Mode its inputs now move
    // the head's anchor instead:
    //   orbit left/right  - the rig turns about the avatar (on foot: the rig's heading, so the avatar stays in front;
    //                       on a seat: vehOff, the look to the side the right stick also turns)
    //   orbit up/down and pan up/down - the view rises or sinks (no pitch: a tilted horizon is a nausea trigger)
    //   pan left/right and pan in/out - the view slides sideways / forwards
    //   zoom (+/- and the slider) - the distance behind and above the avatar (kBehind, kAbove), scaled as the desktop
    //                       scales its rear-view offset (LLAgentCamera::calcCameraPositionTargetGlobal: mCameraZoomFraction
    //                       x getCameraOffsetInitial(), slider <-> fraction as getCameraZoomFraction/setCameraZoomFraction)
    //   presets (Rear, Front, Side, Third Person, Reset View) - back to the default place, facing the avatar from the
    //                       preset's own direction (its CameraOffsetRearView, loaded by LLFloaterCamera::switchToPreset)
    // A sit or a stand, and leaving VR, put it all back (gView.sit), so a nudge made in a train seat is not carried off.
    struct View { F32 fwd = 0.f, left = 0.f, up = 0.f, zoom = 1.f; S32 sit = -1; };
    View gView;
    // Source: llagentcamera.cpp:68-70 MIN_ZOOM_FRACTION 0.25, MAX_ZOOM_FRACTION 8 (the desktop's zoom range, file-static)
    constexpr F32 kZoomMin = 0.25f, kZoomMax = 8.f;
    // the VR's own rates: slower than the desktop's 5 m/s pan and 90 deg/s orbit (llagentcamera.cpp:1398-1400), for
    // fine steps out of a carriage roof and a gentle turn in a headset
    constexpr F32 kNudgeRate = 1.f;                     // metres per second at full key
    constexpr F32 kOrbitRate = 45.f * DEG_TO_RAD;       // radians per second at full key
    constexpr F32 kNudgeFlat = 10.f, kNudgeUp = 5.f;    // metres the anchor may be moved, sideways/forwards and up/down
    void resetView() { const S32 sit = gView.sit; gView = View(); gView.sit = sit; }
    const char* gViewLog = nullptr;   // a camera-controls change to log once the next head is placed (logView)
    void logView(const char* why);

    LLVector3 avatarHeading()
    {
        LLVector3 fwd = gAgent.getAtAxis();
        fwd.mV[VZ] = 0.f;
        if (fwd.normVec() < 1e-3f) fwd = LLVector3::x_axis;
        return fwd;
    }

    // [VR VEHICLE] seated on an object: the avatar's facing in the world, through the seat's render matrix (the same
    // transform avatarEyes takes for a seated avatar's position); yaw only
    bool onVehicle() { return isAgentAvatarValid() && gAgentAvatarp->isSitting() && gAgentAvatarp->getParent(); }
    LLVector3 vehicleHeading()
    {
        if (!onVehicle()) return avatarHeading();
        const LLMatrix4& mat = ((LLViewerObject*)gAgentAvatarp->getParent())->getRenderMatrix();
        const LLVector3 p0 = gAgentAvatarp->getPosition() * mat;
        const LLVector3 p1 = (gAgentAvatarp->getPosition() + LLVector3::x_axis * gAgentAvatarp->getRotation()) * mat;
        LLVector3 fwd = p1 - p0;
        fwd.mV[VZ] = 0.f;
        if (fwd.normVec() < 1e-3f) return avatarHeading();
        return fwd;
    }

    void buildMap(const wolfvr::HeadPose& hp)
    {
        const LLVector3 here = gAgent.getPositionAgent();
        if (!gRig.set || gAgent.getTeleportState() != LLAgent::TELEPORT_NONE || (here - gRig.at).length() > 50.f)
        {
            gRig.fwd = avatarHeading();   // entering VR, a teleport, or a jump of more than 50 m (a region crossing)
            gRig.set = true;
        }
        gRig.at = here;
        const bool vehicle = onVehicle();   // [VR VEHICLE] the rig follows the seat
        if (vehicle != gRig.vehicle) { gRig.vehicle = vehicle; gRig.vehOff = 0.f; }
        if (vehicle)
        {
            gRig.fwd = vehicleHeading();
            gRig.fwd.rotVec(gRig.vehOff, LLVector3::z_axis);
            gRig.fwd.mV[VZ] = 0.f;
            gRig.fwd.normVec();
        }
        const LLVector3 fwd = gRig.fwd;
        gMap.fwd = fwd;
        gMap.up = LLVector3::z_axis;
        gMap.left = gMap.up % fwd;
        std::memcpy(gMap.q, hp.q, sizeof gMap.q);
        gMap.has_p = hp.has_pos;
        std::memcpy(gMap.p, hp.pos, sizeof gMap.p);
        // [VR VIEW 2026-11-04] Paul: "when i'm in 3d vr i'm inside my avatar's body ... i want to see my avatar and have
        // the option to hide it". Default: as WolfStorm VR (wolfstorm/js/rendering/render_manager.js _placeVrRig), the
        // headset's floor is placed behind and above the avatar by the desktop's own rear-view offset (settings.xml
        // CameraOffsetRearView [-3, 0, 0.75] x CameraOffsetScale), along the avatar's heading, and the head is wherever
        // the headset puts it above that floor (its real height and steps, 1:1). WolfVRHideAvatar: first person at the
        // avatar's eyes, with the avatar and its attachments not drawn (displayFrame), plus the headset's lean.
        static LLCachedControl<bool> hide_me(gSavedSettings, "WolfVRHideAvatar", false);
        const S32 sit = isAgentAvatarValid() && gAgentAvatarp->isSitting() ? (gAgentAvatarp->getParent() ? 2 : 1) : 0;
        // [VR CAMERA 2026-11-04] Paul, sitting at his desk (device line: head 0.89 m above the floor): "my camera was in
        // the middle of my avatars back instead of up in the air". The camera placed from the headset's FLOOR gives a
        // seated resident a seated height. Now the view is anchored to the AVATAR whatever the resident's own posture:
        // shown, 1.75 m behind its eyes and 0.45 m above them (seen from behind and a little above, close enough that the
        // avatar is near); hidden (WolfVRHideAvatar), at its eyes. The headset adds its own lean from where it was when
        // VR started (a step of more than a metre re-centres it), so leaning still gives real parallax.
        constexpr F32 kBehind = 1.75f, kAbove = 0.45f;
        if (gView.sit != sit) { resetView(); gView.sit = sit; }   // [VR CAMERA CONTROLS] a sit or a stand starts afresh
        LLVector3 base = avatarEyes();
        if (!hide_me) base += gMap.fwd * (-kBehind * gView.zoom) + gMap.up * (kAbove * gView.zoom);
        base += gMap.fwd * gView.fwd + gMap.left * gView.left + gMap.up * gView.up;   // [VR CAMERA CONTROLS]
        if (hp.has_pos)
        {
            if (!gLean.set || gLean.sit != sit) { std::memcpy(gLean.p0, hp.pos, sizeof gLean.p0); gLean.set = true; gLean.sit = sit; }
            F32 d[3] = {hp.pos[0] - gLean.p0[0], hp.pos[1] - gLean.p0[1], hp.pos[2] - gLean.p0[2]};
            const F32 n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (n > 1.0f) { std::memcpy(gLean.p0, hp.pos, sizeof gLean.p0); d[0] = d[1] = d[2] = 0.f; }
            else if (n > kLeanMax) { for (F32& c : d) c *= kLeanMax / n; }
            base += refToAgent(gMap, d[0], d[1], d[2]);
        }
        gMap.base = base;
        gMap.valid = true;
        if (gViewLog) { logView(gViewLog); gViewLog = nullptr; }   // [VR CAMERA CONTROLS] with this frame's head
    }

    // one line in the log when a camera-controls move ends or a preset is chosen (not per frame): what the resident did,
    // and where the head now is against the avatar's eyes, so a "still in the roof" report can be read from the log
    void logView(const char* why)
    {
        const LLVector3 head = gMap.base - avatarEyes();
        const F32 look = onVehicle() ? gRig.vehOff : std::atan2((avatarHeading() % gRig.fwd).mV[VZ], avatarHeading() * gRig.fwd);
        LL_INFOS("WolfVR") << llformat("VR camera controls (%s): view moved forward %.2f m, left %.2f m, up %.2f m, zoom x%.2f, "
                                       "looking %.0f degrees left of the %s; head %.2f m above the avatar's eyes, %.2f m from them",
                                       why, gView.fwd, gView.left, gView.up, gView.zoom, look * RAD_TO_DEG,
                                       onVehicle() ? "seat's facing" : "avatar's facing", head.mV[VZ], head.length()) << LL_ENDL;
    }

    // [VR WORLD POINTER 2026-11-04] Paul: "I couldn't point and sit on anything". The right controller's ray, when it
    // is not on the action bar, is the mouse: on something drawn on the HUDs layer it is the mouse there; anywhere
    // else it finds what it points at in the world (the pipeline's own ray test, LLPipeline::lineSegmentIntersectInWorld,
    // the one cursorIntersect uses) and puts the mouse on that point as seen from the head, so the viewer's own hover,
    // click, touch, sit-on-click, right-click menu and click-to-walk all run exactly as with the desktop mouse
    // (LLViewerWindow::handleMouseMove / handleMouseDown / handleRightMouseDown -> LLToolPie, pickImmediate).
    enum class Aim { NONE, UI, WORLD };
    struct Pointer
    {
        F64 heard = 0;               // last ray (0 = none)
        F32 o[3] = {0, 0, 0}, d[3] = {0, 0, -1};
        bool has_layer = false;
        F32 lu = 0, lv = 0;
        Aim aim = Aim::NONE;
        Aim held[3] = {Aim::NONE, Aim::NONE, Aim::NONE};   // a button down captures what it was pressed on
        LLCoordGL pos;
        bool pos_ok = false;
        F32 dist = -1.f;             // metres along the ray to what it hits (-1 nothing)
        bool prim = false;           // what it hits is an object (not the ground)
        LLVector3 dbg_dir;           // [VR LEAN] debug only (WolfVRDebugStats): the direction it was projected along
        F64 cast_at = 0;
        std::string sent;            // the last "aim" message
        bool idle = false;           // no ray, and the page already told so
        LLUUID obj;                  // [VR SIT] the last object (its root) the ray was on, and when
        F64 obj_at = 0;
        F64 sent_at = 0;
    };
    Pointer gPtr;
    F64 gPointerUsed = 0;            // the headset's pointer (any mode) was used: the window counts the mouse as in it
    constexpr F32 kReach = 64.f;     // metres the pointer looks along its ray

    // [VR HUD LAYER 2026-11-04] The viewer's UI layer (HUD attachments + the 2D UI: floaters, notices, toolbars) drawn a
    // second time, into its own transparent target, for the headset - the desktop's own frame is not touched. At most
    // 30 a second; read back asynchronously like the world picture (pixel buffers + fences, collected later).
    struct Layer
    {
        LLRenderTarget rt;
        LLRenderTarget ui;   // [VR LAYER ORDER 2026-11-04] the 2D UI on its own, cleared of junk, then laid over the HUDs
        GLuint pbo[kSlots] = {0, 0, 0};
        GLsync fence[kSlots] = {nullptr, nullptr, nullptr};
        bool slot_live[kSlots] = {false, false, false};
        bool vk_ready = false;
        F64 issued[kSlots] = {0, 0, 0};
        U32 ww = 0, wh = 0;              // the window size the target is made for
        U32 w = 0, h = 0;                // the picture size (the window, scaled to fit 1600 x 900) the buffers are for
        GLuint sfbo = 0, stex = 0;       // the scaled copy that is read back
        int next = 0;
        F64 last = 0;
        F64 cost = 0, cost_n = 0, since = 0;   // draw time of the layer pass, for the log
        std::vector<uint8_t> buf;        // top row first, handed to the stream
        std::vector<uint8_t> alpha;      // the last collected layer's coverage, for "is there anything to click"
        U32 aw = 0, ah = 0;
    };
    Layer gLayer;

    // [VR PANELS 2026-11-04] Paul: "huds etc everything should be drawn in the headset ... a proper vr interface ...
    // migrate the floaters to the headset". Each open window (every floater in the floater view: map, inventory, IM,
    // people, dialogs, notices that are floaters) is told to the headset by name and rectangle on the UI layer
    // picture; the page cuts it out of that picture and shows it as its OWN panel in an arc in front of the resident,
    // where it stays put in the room (as Virtual Desktop's and SteamVR's desktop windows do), and a point at it is the
    // mouse on that window. The rest of the layer (HUD attachments, menus, tips) stays the head-locked HUD band.
    // Sent only when the list changes. Rectangles: 0..1 of the window, from its top-left (the layer picture's axes).
    // [VR WOLF SCREENS 2026-11-04] the Wolf instruments the viewer draws itself (main_view.xml): flight deck, car
    // dashboard, ship's helm, game HUD, border banner, loading notice - found once by name
    const std::vector<LLHandle<LLView>>& wolfScreens()
    {
        static std::vector<LLHandle<LLView>> s;
        static bool found = false;
        if (!found && gViewerWindow && gViewerWindow->getRootView())
        {
            found = true;
            for (const char* n : {"wolf_flight_deck", "wolf_car_dashboard", "wolf_helm_hud", "wolf_game_hud", "wolf_border_banner",
                                  "wolf_loading_notice"})
                if (LLView* v = gViewerWindow->getRootView()->findChildView(n, true)) s.push_back(v->getHandle());
        }
        return s;
    }

    std::string gPanelsSent;
    F64 gPanelsAt = 0;
    void sendPanels()
    {
        if (!gFloaterView || !gViewerWindow) return;
        const LLVector2 ds = gViewerWindow->getDisplayScale();
        const F32 W = (F32)llmax(1, gViewerWindow->getWindowWidthRaw()), H = (F32)llmax(1, gViewerWindow->getWindowHeightRaw());
        std::string list;
        int n = 0;
        // [VR PANELS] the windows top first (the floater view's child list starts with the front one); each panel also
        // gets the parts of it a window IN FRONT of it covers on the desktop ("o"), which the page leaves out of it -
        // Paul: "you can see bits of screens appearing" (video frames 18-22: the QR window over the inventory's corner)
        std::vector<LLRect> above;   // raw pixels, GL coordinates
        const auto esc = [](const std::string& t) {
            std::string o;
            for (char c : t) { if (c == '"' || c == '\\') { o += '\\'; o += c; } else if ((unsigned char)c >= 32) o += c; }
            return o;
        };
        auto uv = [&](const LLRect& r) {
            return llformat("[%.4f,%.4f,%.4f,%.4f]", llclamp(r.mLeft / W, 0.f, 1.f), llclamp(1.f - r.mTop / H, 0.f, 1.f),
                            llclamp(r.mRight / W, 0.f, 1.f), llclamp(1.f - r.mBottom / H, 0.f, 1.f));
        };
        for (LLView* v : *gFloaterView->getChildList())
        {
            LLFloater* f = dynamic_cast<LLFloater*>(v);
            if (!f || !f->isShown() || !f->isInVisibleChain()) continue;
            // [VR WINDOW 2026-11-04] never the VR window itself (its QR code and address are for the desktop)
            if (f->getInstanceName() == "wolf_vr_stream") continue;
            const LLRect s = f->calcScreenRect();
            const LLRect r(ll_round(s.mLeft * ds.mV[VX]), ll_round(s.mTop * ds.mV[VY]), ll_round(s.mRight * ds.mV[VX]), ll_round(s.mBottom * ds.mV[VY]));
            if (r.getWidth() < 0.01f * W || r.getHeight() < 0.01f * H) continue;
            if (n < 12)
            {
                // the window's own name (one per kind, plus its key for the ones that open many: IMs, profiles)
                std::string id = f->getInstanceName();
                if (f->getKey().isDefined()) id += ":" + f->getKey().asString();
                std::string title = f->getTitle();
                LLStringUtil::truncate(title, 60);
                LLStringUtil::truncate(id, 80);
                std::string over;
                for (const LLRect& a : above)
                {
                    LLRect i = r;
                    i.intersectWith(a);
                    if (i.getWidth() <= 0 || i.getHeight() <= 0) continue;
                    over += (over.empty() ? "" : ",") + uv(i);
                }
                list += llformat("%s{\"k\":\"%s\",\"n\":\"%s\",\"r\":%s,\"o\":[%s]}", n ? "," : "", esc(id).c_str(),
                                 esc(title).c_str(), uv(r).c_str(), over.c_str());
                ++n;
            }
            above.push_back(r);
        }
        const std::string msg = "{\"t\":\"panels\",\"p\":[" + list + "]}";
        const F64 now = LLTimer::getTotalSeconds();
        if (msg == gPanelsSent && now - gPanelsAt < 2.0) return;   // and again every 2 s, for a page that just connected
        gPanelsSent = msg;
        gPanelsAt = now;
        WolfVRStream::sendText(msg);
    }
    bool gLayerDownIgnored[3] = {false, false, false};   // a press on an empty part of the layer, and its release

    void finishLayerRead(const uint8_t* src_bytes, bool top_row_first, F64 capture_ms)
    {
        const size_t row = (size_t)gLayer.w * 4, bytes = row * gLayer.h;
        gLayer.buf.resize(bytes);
        gLayer.alpha.resize((size_t)gLayer.w * gLayer.h);
        for (U32 y = 0; y < gLayer.h; ++y)
        {
            const uint8_t* src = src_bytes + (size_t)(top_row_first ? y : (gLayer.h - 1 - y)) * row;
            uint8_t* d = &gLayer.buf[(size_t)y * row];
            if (d != src) std::memcpy(d, src, row);
            uint8_t* a = &gLayer.alpha[(size_t)y * gLayer.w];
            for (U32 x = 0; x < gLayer.w; ++x)
            {
                // [VR HUD ALPHA] a pixel with colour but no alpha is a HUD attachment's (drawn with alpha writes off
                // by the pipeline): opaque, as it is on the desktop
                uint8_t al = d[4 * x + 3];
                if (!al && (d[4 * x] | d[4 * x + 1] | d[4 * x + 2]) > 3) { al = 255; d[4 * x + 3] = 255; }
                a[x] = al;
            }
        }
        gLayer.aw = gLayer.w;
        gLayer.ah = gLayer.h;
        WolfVRStream::submitLayer(gLayer.buf, gLayer.w, gLayer.h, capture_ms);
    }

    void freeLayer()
    {
        if (gGLManager.mIsNativeVulkan)
        {
            WolfVkNative::vrReleaseLayer();
        }
        else
        {
            for (int i = 0; i < kSlots; ++i)
            {
                if (gLayer.fence[i]) glDeleteSync(gLayer.fence[i]);
                gLayer.fence[i] = nullptr;
            }
            if (gLayer.pbo[0]) glDeleteBuffers(kSlots, gLayer.pbo);
            if (gLayer.sfbo) glDeleteFramebuffers(1, &gLayer.sfbo);
            if (gLayer.stex) glDeleteTextures(1, &gLayer.stex);
        }
        for (int i = 0; i < kSlots; ++i) { gLayer.fence[i] = nullptr; gLayer.pbo[i] = 0; gLayer.slot_live[i] = false; }
        gLayer.sfbo = gLayer.stex = 0;
        gLayer.vk_ready = false;
        gLayer.rt.release();
        gLayer.ui.release();
        gLayer.w = gLayer.h = gLayer.ww = gLayer.wh = 0;
        gLayer.next = 0;
    }

    // Anything drawn near window pixel (x, y) (GL coordinates, origin bottom-left) in the last layer picture?
    bool layerHasPixel(S32 x, S32 y)
    {
        if (gLayer.alpha.empty() || !gLayer.aw || !gLayer.ah || !gLayer.ww || !gLayer.wh) return true;   // not known yet
        // window pixels -> the scaled picture's pixels
        x = (S32)((F64)x * gLayer.aw / gLayer.ww);
        y = (S32)((F64)y * gLayer.ah / gLayer.wh);
        const S32 row = (S32)gLayer.ah - 1 - y;                              // the buffer is top row first
        for (S32 dy = -3; dy <= 3; ++dy)
        {
            for (S32 dx = -3; dx <= 3; ++dx)
            {
                const S32 px = x + dx, py = row + dy;
                if (px < 0 || py < 0 || px >= (S32)gLayer.aw || py >= (S32)gLayer.ah) continue;
                if (gLayer.alpha[(size_t)py * gLayer.aw + px] >= 8) return true;
            }
        }
        return false;
    }

    void freeGl()
    {
        if (gGLManager.mIsNativeVulkan)
        {
            WolfVkNative::vrReleaseCapture();
        }
        else
        {
            for (int i = 0; i < kSlots; ++i)
            {
                if (gCap.fence[i]) glDeleteSync(gCap.fence[i]);
                gCap.fence[i] = nullptr;
            }
            if (gCap.pbo[0]) glDeleteBuffers(kSlots, gCap.pbo);
            if (gCap.fbo) glDeleteFramebuffers(1, &gCap.fbo);
            if (gCap.tex) glDeleteTextures(1, &gCap.tex);
            if (gCap.dpbo[0]) glDeleteBuffers(kSlots, gCap.dpbo);
            if (gCap.dfbo) glDeleteFramebuffers(1, &gCap.dfbo);
            if (gCap.drb) glDeleteRenderbuffers(1, &gCap.drb);
        }
        gCap = Capture();
    }

    // [VR BIG SCREEN VULKAN 2026-11-09] the three window-sized textures; the program is kept across sizes
    void freeVkBigTextures()
    {
        GLuint fbos[3] = { gVkBig.world_fbo, gVkBig.ui_fbo, gVkBig.out_fbo };
        GLuint texs[3] = { gVkBig.world_tex, gVkBig.ui_tex, gVkBig.out_tex };
        for (int i = 0; i < 3; ++i)
        {
            if (fbos[i]) glDeleteFramebuffers(1, &fbos[i]);
            if (texs[i]) glDeleteTextures(1, &texs[i]);
        }
        gVkBig.world_fbo = gVkBig.ui_fbo = gVkBig.out_fbo = 0;
        gVkBig.world_tex = gVkBig.ui_tex = gVkBig.out_tex = 0;
        gVkBig.w = gVkBig.h = 0;
        gVkBig.kept = false;
    }

    void freeVkBig()
    {
        freeVkBigTextures();
        if (gVkBig.prog) glDeleteProgram(gVkBig.prog);
        if (gVkBig.vao) glDeleteVertexArrays(1, &gVkBig.vao);
        gVkBig = VkBigScreen();
    }

    // one RGBA8 texture + framebuffer of the window's size (GL 4.6 core 8.5 glTexImage2D, 9.2.8 glFramebufferTexture2D)
    bool makeVkBigTarget(GLuint& tex, GLuint& fbo, S32 w, S32 h)
    {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return ok;
    }

    // the composite program: compositeF.glsl's arithmetic for the world and UI layers (its scene layer is empty unless
    // the debug overlay is on), one texel per pixel (texelFetch: the Vulkan composite samples each layer at its texel
    // centres, compositeV.glsl), on a full-screen triangle from gl_VertexID (GLSL 3.30 core: the viewer's context)
    bool makeVkBigProgram()
    {
        if (gVkBig.prog) return true;
        if (gVkBig.failed) return false;
        static const char* const vert =
            "#version 330 core\n"
            "void main()\n"
            "{\n"
            "    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);\n"
            "    gl_Position = vec4(p, 0.0, 1.0);\n"
            "}\n";
        static const char* const frag =
            "#version 330 core\n"
            "uniform sampler2D worldTex;\n"
            "uniform sampler2D uiTex;\n"
            "out vec4 frag_color;\n"
            "void main()\n"
            "{\n"
            "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
            "    vec4 world = texelFetch(worldTex, p, 0);\n"
            "    vec4 ui = texelFetch(uiTex, p, 0);\n"
            "    frag_color = vec4(ui.rgb + world.rgb * (1.0 - ui.a), 1.0);\n"
            "}\n";
        auto compile = [](GLenum type, const char* src) -> GLuint
        {
            GLuint s = glCreateShader(type);
            glShaderSource(s, 1, &src, nullptr);
            glCompileShader(s);
            GLint ok = GL_FALSE;
            glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
            if (ok != GL_TRUE)
            {
                char log[512] = { 0 };
                glGetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
                LL_WARNS("WolfVR") << "Big Screen (Vulkan mode) composite shader: " << log << LL_ENDL;
                glDeleteShader(s);
                return 0;
            }
            return s;
        };
        const GLuint vs = compile(GL_VERTEX_SHADER, vert);
        const GLuint fs = vs ? compile(GL_FRAGMENT_SHADER, frag) : 0;
        GLint linked = GL_FALSE;
        if (vs && fs)
        {
            gVkBig.prog = glCreateProgram();
            glAttachShader(gVkBig.prog, vs);
            glAttachShader(gVkBig.prog, fs);
            glLinkProgram(gVkBig.prog);
            glGetProgramiv(gVkBig.prog, GL_LINK_STATUS, &linked);
        }
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        if (linked != GL_TRUE)
        {
            if (gVkBig.prog) glDeleteProgram(gVkBig.prog);
            gVkBig.prog = 0;
            gVkBig.failed = true;
            LL_WARNS("WolfVR") << "Big Screen (Vulkan mode): the composite program would not build; the headset gets the interface without the world" << LL_ENDL;
            return false;
        }
        gVkBig.loc_world = glGetUniformLocation(gVkBig.prog, "worldTex");
        gVkBig.loc_ui = glGetUniformLocation(gVkBig.prog, "uiTex");
        glGenVertexArrays(1, &gVkBig.vao);   // core profile: a vertex array must be bound to draw, even with no arrays
        return true;
    }

    // the window-sized textures for this frame's window size (false: not available, Big Screen reads the back buffer)
    bool ensureVkBigTextures(S32 w, S32 h)
    {
        if (w <= 0 || h <= 0) return false;
        if (gVkBig.w == w && gVkBig.h == h && gVkBig.out_fbo) return true;
        freeVkBigTextures();
        if (!makeVkBigTarget(gVkBig.world_tex, gVkBig.world_fbo, w, h) || !makeVkBigTarget(gVkBig.ui_tex, gVkBig.ui_fbo, w, h)
            || !makeVkBigTarget(gVkBig.out_tex, gVkBig.out_fbo, w, h))
        {
            freeVkBigTextures();
            return false;
        }
        gVkBig.w = w;
        gVkBig.h = h;
        return true;
    }

    // [VR BIG SCREEN VULKAN] at swap: out = composite(kept world, back buffer's UI), as compositeF.glsl. Returns the
    // framebuffer to read the Big Screen picture from, or 0 (the back buffer, as in OpenGL mode) when there is no kept
    // world for this very frame (the login screen: the whole frame is then in the back buffer, as Vulkan composites it
    // over an empty world) or the program is not available. The caller has saved the read/draw framebuffers and turned
    // GL_FRAMEBUFFER_SRGB and the scissor test off (captureInto).
    GLuint composeVkBigScreen(S32 ww, S32 wh)
    {
        // [W111 VIDEO 2026-11-24] the video recorder (wolfrecorder.cpp) and Big Screen can both want the composite in the
        // same frame: made once, the second asker gets the same framebuffer
        if (gVkBig.composed && gVkBig.composed_frame == LLFrameTimer::getFrameCount() && ww == gVkBig.w && wh == gVkBig.h)
        {
            return gVkBig.out_fbo;
        }
        const bool kept = gVkBig.kept && gVkBig.kept_frame == LLFrameTimer::getFrameCount();
        gVkBig.kept = false;
        gVkBig.composed = false;
        if (!kept || ww != gVkBig.w || wh != gVkBig.h || !makeVkBigProgram()) return 0;
        // the UI: the back buffer as it is at swap (GL 4.6 core 18.3.1 glBlitFramebuffer, same size, so 1:1)
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadBuffer(GL_BACK);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gVkBig.ui_fbo);
        glBlitFramebuffer(0, 0, ww, wh, 0, 0, ww, wh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        // the pass, with every state it touches put back afterwards
        GLint prog = 0, vao = 0, active = 0, tex0 = 0, tex1 = 0, vp[4] = { 0, 0, 0, 0 };
        glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
        glGetIntegerv(GL_VIEWPORT, vp);
        glActiveTexture(GL_TEXTURE0); glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex0);
        glActiveTexture(GL_TEXTURE1); glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex1);
        const GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST), cull = glIsEnabled(GL_CULL_FACE);
        GLboolean mask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
        glGetBooleanv(GL_COLOR_WRITEMASK, mask);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gVkBig.out_fbo);
        glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glViewport(0, 0, ww, wh);
        glUseProgram(gVkBig.prog);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gVkBig.world_tex);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, gVkBig.ui_tex);
        glUniform1i(gVkBig.loc_world, 0);
        glUniform1i(gVkBig.loc_ui, 1);
        glBindVertexArray(gVkBig.vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray((GLuint)vao);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, (GLuint)tex1);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, (GLuint)tex0);
        glActiveTexture((GLenum)active);
        glUseProgram((GLuint)prog);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
        glColorMask(mask[0], mask[1], mask[2], mask[3]);
        if (blend) glEnable(GL_BLEND);
        if (depth) glEnable(GL_DEPTH_TEST);
        if (cull) glEnable(GL_CULL_FACE);
        gVkBig.composed = true;                                     // [W111 VIDEO 2026-11-24/]
        gVkBig.composed_frame = LLFrameTimer::getFrameCount();
        return gVkBig.out_fbo;
    }

    bool makeGl(U32 w, U32 h)
    {
        freeGl();
        if (gGLManager.mIsNativeVulkan)
        {
            U32 dw = 0, dh = 0;
            if (!WolfVkNative::vrEnsureCapture(w, h, w >= 64 && h >= 64, dw, dh))
            {
                LL_WARNS("WolfVR") << "VR: could not make Vulkan capture target " << w << "x" << h << LL_ENDL;
                return false;
            }
            gCap.w = w;
            gCap.h = h;
            gCap.dw = dw;
            gCap.dh = dh;
            gCap.depth_checked = true;
            gCap.depth_ok = (dw > 0 && dh > 0);
            gCap.vk_ready = true;
            return true;
        }
        glGenTextures(1, &gCap.tex);
        glBindTexture(GL_TEXTURE_2D, gCap.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &gCap.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, gCap.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gCap.tex, 0);
        const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glGenBuffers(kSlots, gCap.pbo);
        for (int i = 0; i < kSlots; ++i)
        {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, gCap.pbo[i]);
            glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)w * h * 4, nullptr, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        if (!ok)
        {
            LL_WARNS("WolfVR") << "big screen: could not make the capture framebuffer" << LL_ENDL;
            freeGl();
            return false;
        }
        gCap.w = w;
        gCap.h = h;
        // [VR DEPTH] the picture's depth grid (3D Mode: two eyes side by side, or the centre view): 1/8 each way
        if (w >= 64 && h >= 64)
        {
            gCap.dw = w / 8;
            gCap.dh = h / 8;
            glGenRenderbuffers(1, &gCap.drb);
            glBindRenderbuffer(GL_RENDERBUFFER, gCap.drb);
            // the scene depth's own format (llrendertarget.cpp:100/:334: 32F under WolfDebugGLDepth32F), as the blit needs
            gCap.dfmt = LLRenderTarget::sWolfDepth32F ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24;
            gCap.dsrc = 0;   // matched to the scene depth's real format at the first copy (matchDepthFormat)
            glRenderbufferStorage(GL_RENDERBUFFER, gCap.dfmt, (GLsizei)gCap.dw, (GLsizei)gCap.dh);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glGenFramebuffers(1, &gCap.dfbo);
            glBindFramebuffer(GL_FRAMEBUFFER, gCap.dfbo);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, gCap.drb);
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
            const bool dok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glGenBuffers(kSlots, gCap.dpbo);
            for (int i = 0; i < kSlots; ++i)
            {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, gCap.dpbo[i]);
                glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)gCap.dw * gCap.dh * 4, nullptr, GL_STREAM_READ);
            }
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            if (!dok)
            {
                LL_WARNS("WolfVR") << "3D Mode: could not make the depth framebuffer; the headset gets pictures without depth" << LL_ENDL;
                gCap.dw = gCap.dh = 0;
            }
        }
        return true;
    }

    // [VR DEPTH FORMAT 2026-11-09] The depth blit needs the same format on both sides (glBlitFramebuffer, OpenGL 4.6 core
    // 18.3.1). The scene depth is GL_DEPTH_COMPONENT24 in OpenGL mode (llrendertarget.cpp:334) but in Vulkan mode, with the
    // G-buffer shared, it is the Vulkan-shared GL_DEPTH_COMPONENT32F (llrendertarget.cpp:316 allocateDepth ->
    // wolfvkgbuffer.cpp depthTexture), so the 24-bit copy failed ("3D Mode: the scene's depth could not be copied",
    // seen 2026-11-09 in a Vulkan session) and every picture went without depth. The renderbuffer now takes the scene
    // depth's own internal format, asked of GL once per depth texture (id and size: the targets are remade on a resize
    // or a sharing change), never per frame. A change of format re-runs the one-time copy check.
    void matchDepthFormat(GLuint tex, U32 w, U32 h)
    {
        if (!gCap.drb || !tex || (tex == gCap.dsrc && w == gCap.dsrc_w && h == gCap.dsrc_h)) return;
        gCap.dsrc = tex; gCap.dsrc_w = w; gCap.dsrc_h = h;
        GLint bound = 0, fmt = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
        glBindTexture(GL_TEXTURE_2D, tex);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &fmt);
        glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
        if (fmt != GL_DEPTH_COMPONENT24 && fmt != GL_DEPTH_COMPONENT32F) return;   // not a format this copy knows: as it was
        if ((GLenum)fmt == gCap.dfmt) return;
        gCap.dfmt = (GLenum)fmt;
        glBindRenderbuffer(GL_RENDERBUFFER, gCap.drb);
        glRenderbufferStorage(GL_RENDERBUFFER, gCap.dfmt, (GLsizei)gCap.dw, (GLsizei)gCap.dh);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        gCap.depth_checked = false;   // check the copy again with the new format
        gCap.depth_ok = false;
        LL_INFOS("WolfVR") << "3D Mode: the depth copy now uses the scene depth's own format ("
                           << (fmt == GL_DEPTH_COMPONENT32F ? "32-bit float" : "24-bit") << ")" << LL_ENDL;
    }

    constexpr F64 kReadbackWaitMs = 25.0;   // [VR READBACK WAIT 2026-11-09] displayFrame: at most this long between the eyes

    // [VR OVERSCAN 2026-11-09] Paul (Quest 3): "When I turn my head to the left and right there's a tiny bit of lag, where
    // there is black"; the stretched edge the page tried next "was a bit worse". Each eye is drawn for a window wider
    // than the headset's own, so a turn shows real picture past the edge of its view until the next picture comes.
    // The headset page sends its eyes' own windows (wolfvr.js eyesOf, "pt"); until 2026-11-09 the page widened them by
    // 4 degrees itself (wolfvr.js EYE_MARGIN_DEG, 2026-11-04) into the same picture size, so that margin cost the middle
    // sharpness. Now the viewer widens them, by as much as the picture's extra pixels pay for (WolfVROverscan:
    // WolfVRStream::frameSize's eye over WolfVRStream::eyeBase): the middle keeps exactly the sharpness the 4-degree
    // window had at the step's own size - kOldMarginDeg of margin at eyeBase pixels, and whatever the extra pixels
    // reach on top. One margin for all four edges and both eyes (the left eye's, solved on the horizontal span, the
    // widest: a Quest 3 eye is 58 + 44 degrees across). The widened windows go out in the picture's header, so the page
    // places the picture over exactly the window it was drawn for.
    constexpr F32 kOldMarginDeg = 4.f;    // wolfvr.js EYE_MARGIN_DEG, 2026-11-04 to 2026-11-09
    constexpr F32 kMaxEdgeDeg = 80.f;     // no edge further than this from straight ahead (tangents run away)
    F32 widenTan(F32 t, F32 sign, F32 deg)
    {
        const F32 a = std::atan(t) + sign * deg * DEG_TO_RAD;
        return std::tan(llclamp(a, -kMaxEdgeDeg * DEG_TO_RAD, kMaxEdgeDeg * DEG_TO_RAD));
    }
    F32 gOverscanDeg = 0.f;   // the margin used for the last pose (the log line below)
    void widenEyeWindows(wolfvr::HeadPose& hp)
    {
        U32 pw = 0, ph = 0;
        WolfVRStream::frameSize(pw, ph);
        const U32 base = WolfVRStream::eyeBase();
        const F32* w = hp.tan;   // the left eye's [L, R, B, T]
        auto span = [&](F32 deg) { return widenTan(w[1], 1.f, deg) - widenTan(w[0], -1.f, deg); };
        F32 deg = kOldMarginDeg;
        if (base > 0 && ph > base && w[1] > w[0])
        {
            // pixels per tangent unit across the middle, as the 4-degree window at the base size had: the margin whose
            // span the bigger picture covers at that same density (span grows with the margin: halve the interval)
            const F32 want = span(kOldMarginDeg) * (F32)ph / (F32)base;
            F32 lo = kOldMarginDeg, hi = 40.f;
            for (int i = 0; i < 24; ++i)
            {
                const F32 mid = 0.5f * (lo + hi);
                (span(mid) < want ? lo : hi) = mid;
            }
            deg = lo;
        }
        for (int i = 0; i < 8; ++i) hp.tan[i] = widenTan(hp.tan[i], (i % 2) ? 1.f : -1.f, deg);   // L, R, B, T: -, +, -, +
        if (std::fabs(deg - gOverscanDeg) > 0.25f)
        {
            gOverscanDeg = deg;
            LL_INFOS("WolfVR") << llformat("VR eye: windows widened %.1f degrees each way (picture eye %u px, %u px before "
                                           "WolfVROverscan)", deg, ph, base) << LL_ENDL;   // once per change, not per frame
        }
    }

    // The window, fitted into the picture keeping its shape (centred, black bars).
    S32 gSrc[4] = {0, 0, 0, 0};   // the part of the window that is copied (GL pixels)
    void fitWindow(S32 ww, S32 wh)
    {
        if (gCap.world)
        {
            // 3D mode: the camera's vertical field of view spans the WORLD view (the window less the menu bar and
            // anything docked: LLViewerWindow::getWorldViewRectRaw, what the 3D projection is set up for), so its
            // centre square is exactly the square 100-degree view. Seen 2026-11-03: the whole-window square had the
            // black menu-bar strip along its top.
            const LLRect wr = gViewerWindow->getWorldViewRectRaw();
            const S32 side = llmax(1, llmin(wr.getWidth(), wr.getHeight()));
            gSrc[0] = wr.mLeft + (wr.getWidth() - side) / 2;
            gSrc[1] = wr.mBottom + (wr.getHeight() - side) / 2;
            gSrc[2] = gSrc[0] + side;
            gSrc[3] = gSrc[1] + side;
            if (gCrop.on)
            {
                // [VR 3D FIX 2026-11-04] the eye's own window was drawn across the whole world view (eyeCrop)
                gSrc[0] = wr.mLeft;
                gSrc[1] = wr.mBottom;
                gSrc[2] = wr.mRight;
                gSrc[3] = wr.mTop;
            }
            gCap.win_w = ww;
            gCap.win_h = wh;
            gCap.x0 = gCap.y0 = 0;
            gCap.x1 = (S32)gCap.w;
            gCap.y1 = (S32)gCap.h;
            if (gEye >= 0)
            {
                // [VR STEREO] the eye's own square half of the side-by-side picture (left half = left eye)
                gCap.x0 = gEye * (S32)gCap.h;
                gCap.x1 = gCap.x0 + (S32)gCap.h;
            }
            return;
        }
        gSrc[0] = gSrc[1] = 0;
        gSrc[2] = ww;
        gSrc[3] = wh;
        gCap.win_w = ww;
        gCap.win_h = wh;
        const F64 sx = (F64)gCap.w / ww, sy = (F64)gCap.h / wh, s = llmin(sx, sy);
        const S32 fw = (S32)(ww * s + 0.5), fh = (S32)(wh * s + 0.5);
        gCap.x0 = ((S32)gCap.w - fw) / 2;
        gCap.y0 = ((S32)gCap.h - fh) / 2;
        gCap.x1 = gCap.x0 + fw;
        gCap.y1 = gCap.y0 + fh;
    }

    // DOM KeyboardEvent.key names (https://developer.mozilla.org/docs/Web/API/UI_Events/Keyboard_event_key_values)
    // to the viewer's own key codes (indra_constants.h). Printable characters go as typed characters instead.
    KEY domKey(const std::string& k)
    {
        static const std::pair<const char*, KEY> kMap[] = {
            {"Enter", KEY_RETURN}, {"Backspace", KEY_BACKSPACE}, {"Tab", KEY_TAB}, {"Escape", KEY_ESCAPE},
            {"ArrowLeft", KEY_LEFT}, {"ArrowRight", KEY_RIGHT}, {"ArrowUp", KEY_UP}, {"ArrowDown", KEY_DOWN},
            {"Delete", KEY_DELETE}, {"Home", KEY_HOME}, {"End", KEY_END}, {"PageUp", KEY_PAGE_UP},
            {"PageDown", KEY_PAGE_DOWN}, {"Insert", KEY_INSERT},
        };
        for (const auto& [name, key] : kMap)
        {
            if (k == name) return key;
        }
        return KEY_NONE;
    }

    MASK maskOf(U32 mods)
    {
        MASK m = MASK_NONE;
        if (mods & 1) m |= MASK_SHIFT;
        if (mods & 2) m |= MASK_CONTROL;
        if (mods & 4) m |= MASK_ALT;
        return m;
    }

    // A point on the picture (0..1 from its top-left) to the viewer window (GL coordinates, origin bottom-left).
    LLCoordGL toWindow(F32 u, F32 v)
    {
        const S32 ww = gViewerWindow->getWindowWidthRaw(), wh = gViewerWindow->getWindowHeightRaw();
        F64 fx = 0.5, fy = 0.5;
        if (gCap.x1 > gCap.x0 && gCap.y1 > gCap.y0)
        {
            fx = (u * gCap.w - gCap.x0) / (F64)(gCap.x1 - gCap.x0);
            fy = (v * gCap.h - gCap.y0) / (F64)(gCap.y1 - gCap.y0);
        }
        fx = llclamp(fx, 0.0, 1.0);
        fy = llclamp(fy, 0.0, 1.0);
        const S32 x = llclamp((S32)(fx * ww), 0, ww - 1);
        const S32 y = llclamp((S32)((1.0 - fy) * wh), 0, wh - 1);
        return LLCoordGL(x, y);
    }
}

namespace WolfVRScreen
{
void release()
{
    freeGl();
    freeVkBig();   // [VR BIG SCREEN VULKAN 2026-11-09]
    freeLayer();
    if (!gEyeBound) gEyeTarget.release();   // [VR EYE OFFSCREEN] (never while bound: release() runs between frames)
    gEyeTargetFailed = false;
    if (gParts.q[0])   // [VR FRAME PARTS]
    {
        if (!gGLManager.mIsNativeVulkan) glDeleteQueries(FrameParts::kQ, gParts.q);
    }
    gParts = FrameParts();
}

// [VR HUD LAYER 2026-11-04] End of render_ui (the right eye's / the only pass): draw the UI layer again into our own
// target, transparent where there is no UI, and send it. Everything the desktop shows over the world is in it - HUD
// attachments (ship helms, flight decks, game HUDs, residents' own), floaters, notices - so every HUD works in the
// headset with no code of its own.
void captureLayer()
{
    if (gSnapshot || gCubeSnapshot || gEye == 0 || !gViewerWindow) return;
    if (!WolfVRStream::layerWanted())
    {
        if (gLayer.w) freeLayer();
        return;
    }
    const F64 now = LLTimer::getTotalSeconds();
    // collect the oldest finished read first (every frame, so the fences never pile up)
    const int old = (gLayer.next + 1) % kSlots;
    if (gGLManager.mIsNativeVulkan)
    {
        if (gLayer.slot_live[old] && WolfVkNative::vrPollLayerSlot(old))
        {
            gLayer.slot_live[old] = false;
            if (WolfVkNative::vrReadLayerSlot(old, gLayer.buf) &&
                gLayer.buf.size() == (size_t)gLayer.w * gLayer.h * 4)
            {
                finishLayerRead(gLayer.buf.data(), /*top_row_first=*/true, (now - gLayer.issued[old]) * 1000.0);
            }
        }
    }
    else if (gLayer.fence[old] && glClientWaitSync(gLayer.fence[old], 0, 0) != GL_TIMEOUT_EXPIRED)
    {
        glDeleteSync(gLayer.fence[old]);
        gLayer.fence[old] = nullptr;
        GLint pack = 0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, gLayer.pbo[old]);
        const size_t row = (size_t)gLayer.w * 4, bytes = row * gLayer.h;
        if (const uint8_t* p = (const uint8_t*)glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_READ_BIT))
        {
            finishLayerRead(p, /*top_row_first=*/false, (now - gLayer.issued[old]) * 1000.0);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
    }
    // 30 a second while something on it moves; 8 a second while it stands still (a change is then seen within 1/8 s,
    // and the rate goes back up at once) - the UI drawn a second time costs the viewer about 2 ms each time
    if (now - gLayer.last < (WolfVRStream::layerIdle() ? 1.0 / 8.0 : 1.0 / 30.0)) return;
    gLayer.last = now;

    const U32 ww = (U32)gViewerWindow->getWindowWidthRaw(), wh = (U32)gViewerWindow->getWindowHeightRaw();
    if (ww < 16 || wh < 16) return;
    if (ww != gLayer.ww || wh != gLayer.wh || !gLayer.rt.isComplete() || (gGLManager.mIsNativeVulkan && !gLayer.vk_ready))
    {
        freeLayer();
        if (!gLayer.rt.allocate(ww, wh, GL_RGBA8, true) || !gLayer.ui.allocate(ww, wh, GL_RGBA8, false))
        {
            LL_WARNS("WolfVR") << "UI layer: could not make the target " << ww << "x" << wh << LL_ENDL;
            return;
        }
        // The picture: the window scaled to fit 1600 x 900 (multiples of 16), sent stacked with its coverage as one
        // JPEG (wolfvrpipe.cpp layerLoop); a bigger desktop window is sharper on the PC, not in the headset.
        // [VR HUD JPEG 2026-11-04] at most 1600 x 900: about 22 pixels a degree on the 72-degree band, near the Quest
        // 3's own 25, as a JPEG picture of a few hundred KB when the UI changes
        const F64 sc = llmin(1.0, llmin(1600.0 / ww, 900.0 / wh));
        const U32 lw = llmax(16u, (U32)(ww * sc) / 16 * 16), lh = llmax(16u, (U32)(wh * sc) / 16 * 16);
        if (gGLManager.mIsNativeVulkan)
        {
            if (!WolfVkNative::vrEnsureLayer(lw, lh))
            {
                LL_WARNS("WolfVR") << "UI layer: could not make Vulkan layer copy " << lw << "x" << lh << LL_ENDL;
                freeLayer();
                return;
            }
            gLayer.vk_ready = true;
        }
        else
        {
            glGenTextures(1, &gLayer.stex);
            glBindTexture(GL_TEXTURE_2D, gLayer.stex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)lw, (GLsizei)lh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glBindTexture(GL_TEXTURE_2D, 0);
            GLint prev = 0;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev);
            glGenFramebuffers(1, &gLayer.sfbo);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gLayer.sfbo);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gLayer.stex, 0);
            const bool ok = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prev);
            if (!ok)
            {
                LL_WARNS("WolfVR") << "UI layer: could not make the scaled copy " << lw << "x" << lh << LL_ENDL;
                freeLayer();
                return;
            }
            glGenBuffers(kSlots, gLayer.pbo);
            for (int i = 0; i < kSlots; ++i)
            {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, gLayer.pbo[i]);
                glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)lw * lh * 4, nullptr, GL_STREAM_READ);
            }
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }
        gLayer.ww = ww;
        gLayer.wh = wh;
        gLayer.w = lw;
        gLayer.h = lh;
    }

    const F64 t0 = LLTimer::getTotalSeconds();
    const bool eye_rect = gEyeRect.active;
    if (eye_rect) useEyeRect(false);   // [VR RENDER SIZE] the HUDs and windows are laid out on the whole window
    F32 saved_cc[4] = { 0.f, 0.f, 0.f, 1.f };
    if (gGLManager.mIsNativeVulkan)
    {
        std::memcpy(saved_cc, LLGLState::sWolfClearColor, sizeof(saved_cc));
        LLGLState::wolfClearColor(0.f, 0.f, 0.f, 0.f);
    }
    // [VR LAYER ORDER 2026-11-04] Paul: "if i open a floater that is over the top of a hud the hud masks it". As on the
    // desktop: the HUD attachments first (their own target), the 2D UI over them. The UI is drawn into a target of its
    // own, cleared of what is not wanted in the headset (below), then laid over the HUDs.
    gLayer.rt.bindTarget();
    gGL.setColorMask(true, true);
    if (!gGLManager.mIsNativeVulkan) glClearColor(0.f, 0.f, 0.f, 0.f);
    gLayer.rt.clear();
    // [VR HUD ALPHA 2026-11-04] render_hud_attachments ends in LLPipeline::renderGeomPostDeferred, which leaves alpha writes
    // OFF (gGL.setColorMask(true, false), pipeline.cpp) when HUD attachments are worn (Paul wears one): their pixels have
    // colour and no alpha, and get their coverage from their colour when the picture is collected (above)
    render_hud_attachments();
    gGL.setColorMask(true, true);
    gGL.flush();
    gLayer.rt.flush();
    gLayer.ui.bindTarget();
    gGL.setColorMask(true, true);
    if (!gGLManager.mIsNativeVulkan) glClearColor(0.f, 0.f, 0.f, 0.f);
    else LLGLState::wolfClearColor(0.f, 0.f, 0.f, 0.f);
    gLayer.ui.clear();
    gGL.setColorMask(true, true);
    // [VR HUD ALPHA] test only (WolfVRDebugUIAlphaOff): the 2D UI drawn with alpha writes off, as the pipeline leaves HUD
    // attachments - so the emulator, whose test avatar wears no HUD, checks that such pixels still reach the headset
    static LLCachedControl<bool> alpha_off(gSavedSettings, "WolfVRDebugUIAlphaOff", false);
    if (alpha_off) gGL.setColorMask(true, false);
    {
        LLGLSDefault gls_default;
        LLGLSUIDefault gls_ui;
        gPipeline.disableLights();
        render_ui_2d();
    }
    gGL.flush();
    {
        // [VR LAYER ALLOW-LIST 2026-11-04] Paul: "if i turn on huds and things appear i do get a lot of other junk". In his
        // video (frames 3-70) the junk was the navigation and favourites bars (inside the world view, so the old
        // "outside the world view" clear never took them), the vehicle icon bar bottom right, and the VR window's own QR
        // code. Now only what is useful in a headset is kept and everything else of the 2D UI is cleared: the windows
        // (each becomes its own panel), menus and pie menus, popups (a combo box's list), notices (toasts), and the Wolf
        // instruments drawn by the viewer (flight deck, car dashboard, ship's helm, game HUD, border banner, loading
        // notice). Never the VR window itself. HUD attachments are drawn AFTER this clear (below), so they all stay.
        const LLVector2 ds = gViewerWindow->getDisplayScale();
        std::vector<LLRect> keep;
        std::string kept;   // debug only: what was kept (WolfVRDebugStats)
        const S32 area = (S32)gLayer.ww * (S32)gLayer.wh;
        // a view kept as its rectangle; a view as big as half the window (a holder or an overlay that spans the screen,
        // such as the Wolf instruments' own full-screen views) is not taken whole: its visible children are, a few
        // levels down, so only what it really draws is kept
        std::function<void(LLView*, int)> add = [&](LLView* v, int depth) {
            if (!v || !v->getVisible() || !v->isInVisibleChain()) return;
            const LLRect r = v->calcScreenRect();
            const LLRect raw(ll_round(r.mLeft * ds.mV[VX]), ll_round(r.mTop * ds.mV[VY]), ll_round(r.mRight * ds.mV[VX]),
                             ll_round(r.mBottom * ds.mV[VY]));
            if (raw.getWidth() <= 0 || raw.getHeight() <= 0) return;
            if (!dynamic_cast<LLFloater*>(v) && (S64)raw.getWidth() * raw.getHeight() * 2 > area)
            {
                if (depth < 4)
                    for (LLView* c : *v->getChildList()) add(c, depth + 1);
                return;
            }
            keep.push_back(raw);
            if (gDebugStats && kept.size() < 900) kept += llformat("%s %dx%d; ", v->getName().c_str(), raw.getWidth(), raw.getHeight());
        };
        if (gFloaterView)
        {
            for (LLView* v : *gFloaterView->getChildList())
            {
                LLFloater* f = dynamic_cast<LLFloater*>(v);
                if (f && f->isShown() && f->getInstanceName() != "wolf_vr_stream") add(f, 0);
            }
        }
        if (gMenuHolder)
            for (LLView* v : *gMenuHolder->getChildList()) add(v, 0);
        for (auto& t : LLInstanceTracker<LLNotificationsUI::LLToast>::instance_snapshot()) add(&t, 0);
        // popups (a combo box's list, opened from a window) are kept; the Wolf instruments are drawn again after the
        // clear (below), whole
        static LLHandle<LLView> s_popups;
        if (!s_popups.get() && gViewerWindow->getRootView())
            if (LLView* v = gViewerWindow->getRootView()->findChildView("popup_holder", true)) s_popups = v->getHandle();
        if (LLView* v = s_popups.get())
            for (LLView* c : *v->getChildList()) add(c, 1);
        static F64 s_kept_log = 0;
        if (gDebugStats && LLTimer::getTotalSeconds() - s_kept_log > 10.0)
        {
            s_kept_log = LLTimer::getTotalSeconds();
            LL_INFOS("WolfVR") << "UI layer keeps: " << kept << LL_ENDL;   // debug only, every 10 s
        }
        // clear the rest: the window cut into a grid at every kept edge, each grid cell outside every kept rectangle
        // cleared (runs of them along a row at once) - at most a few hundred scissored clears
        const S32 W = (S32)gLayer.ww, H = (S32)gLayer.wh;
        std::vector<S32> xs = {0, W}, ys = {0, H};
        for (const LLRect& r : keep)
        {
            xs.push_back(llclamp(r.mLeft, 0, W)); xs.push_back(llclamp(r.mRight, 0, W));
            ys.push_back(llclamp(r.mBottom, 0, H)); ys.push_back(llclamp(r.mTop, 0, H));
        }
        std::sort(xs.begin(), xs.end()); xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
        std::sort(ys.begin(), ys.end()); ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
        const GLboolean sc = gGLManager.mIsNativeVulkan ? GL_FALSE : glIsEnabled(GL_SCISSOR_TEST);
        const S32 saved_sc[4] = { LLGLState::sWolfScissor[0], LLGLState::sWolfScissor[1], LLGLState::sWolfScissor[2], LLGLState::sWolfScissor[3] };
        std::unique_ptr<LLGLEnable> vk_scissor;
        if (gGLManager.mIsNativeVulkan)
        {
            vk_scissor = std::make_unique<LLGLEnable>(GL_SCISSOR_TEST);
            LLGLState::wolfClearColor(0.f, 0.f, 0.f, 0.f);
        }
        else
        {
            glEnable(GL_SCISSOR_TEST);
            glClearColor(0.f, 0.f, 0.f, 0.f);
        }
        for (size_t j = 0; j + 1 < ys.size(); ++j)
        {
            const S32 cy = (ys[j] + ys[j + 1]) / 2;
            S32 run = -1;
            for (size_t i = 0; i + 1 <= xs.size(); ++i)
            {
                bool covered = true;
                if (i + 1 < xs.size())
                {
                    const S32 cx = (xs[i] + xs[i + 1]) / 2;
                    covered = std::any_of(keep.begin(), keep.end(),
                                          [&](const LLRect& r) { return cx >= r.mLeft && cx < r.mRight && cy >= r.mBottom && cy < r.mTop; });
                }
                if (!covered && run < 0) run = (S32)i;
                if (covered && run >= 0)
                {
                    if (gGLManager.mIsNativeVulkan)
                    {
                        LLGLState::wolfSetScissor(xs[run], ys[j], xs[i] - xs[run], ys[j + 1] - ys[j]);
                        LLGLState::wolfClear(GL_COLOR_BUFFER_BIT);
                    }
                    else
                    {
                        glScissor(xs[run], ys[j], xs[i] - xs[run], ys[j + 1] - ys[j]);
                        glClear(GL_COLOR_BUFFER_BIT);
                    }
                    run = -1;
                }
            }
        }
        if (gGLManager.mIsNativeVulkan)
        {
            vk_scissor.reset();
            LLGLState::wolfSetScissor(saved_sc[0], saved_sc[1], saved_sc[2], saved_sc[3]);
            LLGLState::wolfClearColor(saved_cc[0], saved_cc[1], saved_cc[2], saved_cc[3]);
        }
        else if (!sc)
        {
            glDisable(GL_SCISSOR_TEST);
        }
    }
    // [VR WOLF SCREENS 2026-11-04] Paul: "none of the huds are working - so flight, cars gaming i just cant see them". The
    // Wolf instruments are views as big as the window that draw themselves (no children to keep), so the clear above
    // took them: each one shown is drawn again here, on its own, exactly as the desktop draws it (LLViewerWindow::draw's
    // UI scale, then the view at its place, as LLView::drawChild does)
    {
        LLGLSUIDefault gls_ui;
        gViewerWindow->setup2DRender();
        gUIProgram.bind();
        gGL.color4f(1, 1, 1, 1);
        for (const auto& h : wolfScreens())
        {
            LLView* v = h.get();
            if (!v || !v->getVisible() || !v->isInVisibleChain()) continue;
            const LLRect r = v->calcScreenRect();
            gGL.pushMatrix();
            LLUI::pushMatrix();
            const LLVector2 dsc = gViewerWindow->getDisplayScale();
            gGL.scaleUI(dsc.mV[VX], dsc.mV[VY], 1.f);
            LLUI::translate((F32)r.mLeft, (F32)r.mBottom);
            v->draw();
            LLUI::popMatrix();
            gGL.popMatrix();
        }
        gUIProgram.unbind();
    }
    gGL.flush();
    gLayer.ui.flush();
    // the UI over the HUDs: premultiplied (the UI's colour is already multiplied by its coverage, captureLayer above)
    gLayer.rt.bindTarget();
    {
        LLGLSUIDefault gls_ui;
        gGL.setColorMask(true, true);
        gl_state_for_2d((S32)gLayer.ww, (S32)gLayer.wh);
        gUIProgram.bind();
        gGL.blendFunc(LLRender::BF_ONE, LLRender::BF_ONE_MINUS_SOURCE_ALPHA);
        gl_draw_scaled_target(0, 0, (S32)gLayer.ww, (S32)gLayer.wh, &gLayer.ui);
        gGL.flush();
        gGL.setSceneBlendType(LLRender::BT_ALPHA);
        gUIProgram.unbind();
    }
    gGL.setColorMask(true, true);
    gGL.flush();
    if (gGLManager.mIsNativeVulkan)
    {
        gLayer.rt.flush();
        const int slot = gLayer.next;
        gLayer.next = (gLayer.next + 1) % kSlots;
        if (gLayer.slot_live[slot])
        {
            WolfVkNative::vrDropLayerSlot(slot);
            gLayer.slot_live[slot] = false;
        }
        if (WolfVkNative::vrQueueLayer(&gLayer.rt, slot))
        {
            gLayer.slot_live[slot] = true;
            gLayer.issued[slot] = now;
        }
    }
    else
    {
        // scale it down into the copy that is read (still bottom row first)
        GLint read_fb = 0, draw_fb = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        if (scissor) glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, gLayer.rt.getFBO());
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gLayer.sfbo);
        glBlitFramebuffer(0, 0, (GLint)gLayer.ww, (GLint)gLayer.wh, 0, 0, (GLint)gLayer.w, (GLint)gLayer.h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, gLayer.sfbo);
        // the read, without waiting: into the slot after the one just collected
        const int slot = gLayer.next;
        gLayer.next = (gLayer.next + 1) % kSlots;
        if (gLayer.fence[slot]) { glDeleteSync(gLayer.fence[slot]); gLayer.fence[slot] = nullptr; }
        GLint pack = 0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, gLayer.pbo[slot]);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, (GLsizei)gLayer.w, (GLsizei)gLayer.h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        gLayer.fence[slot] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        gLayer.issued[slot] = now;
        glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        gLayer.rt.flush();
    }
    gGL.setColorMask(true, false);
    if (eye_rect) useEyeRect(true);
    sendPanels();   // [VR PANELS]

    gParts.layer += LLTimer::getTotalSeconds() - t0;   // [VR FRAME PARTS] the HUD layer's share of the right eye
    if (!gDebugStats) return;   // [VR LEAN] no measuring unless asked for
    gLayer.cost += LLTimer::getTotalSeconds() - t0;
    gLayer.cost_n++;
    if (!gLayer.since) gLayer.since = now;
    if (now - gLayer.since >= 10.0)
    {
        LL_INFOS("WolfVR") << "UI layer: " << gLayer.w << "x" << gLayer.h << ", " << gLayer.cost_n / (now - gLayer.since)
                           << " passes/s, " << gLayer.cost / llmax(1.0, gLayer.cost_n) * 1000.0 << " ms each (CPU)" << LL_ENDL;
        gLayer.cost = gLayer.cost_n = 0;
        gLayer.since = now;
    }
}

namespace
{
// [VR 3D FIX 2026-11-04] Test only (WolfVRDebugEyeDump, switches itself off): the two eyes of one stereo picture as
// PNG files in the logs folder, and how they were drawn, so the depth can be measured on the PC (disparity).
void maybeDumpEyes(const std::vector<uint8_t>& rgba, U32 w, U32 h, const wolfvr::HeadPose& hp)
{
    static LLCachedControl<bool> dump(gSavedSettings, "WolfVRDebugEyeDump", false);
    if (!dump || !hp.stereo || w != 2 * h || rgba.size() < (size_t)w * h * 4) return;
    gSavedSettings.setBOOL("WolfVRDebugEyeDump", false);
    const U32 ew = w / 2;
    for (int e = 0; e < 2; ++e)
    {
        LLPointer<LLImageRaw> raw = new LLImageRaw((U16)ew, (U16)h, 4);
        U8* dst = raw->getData();
        // LLImageRaw keeps the bottom row first (GL order); the picture is top row first
        for (U32 y = 0; y < h; ++y)
            std::memcpy(dst + (size_t)y * ew * 4, &rgba[((size_t)(h - 1 - y) * w + (size_t)e * ew) * 4], (size_t)ew * 4);
        LLPointer<LLImagePNG> png = new LLImagePNG;
        const std::string path = gDirUtilp->getExpandedFilename(LL_PATH_LOGS, e ? "wolfvr_eye_right.png" : "wolfvr_eye_left.png");
        if (!png->encode(raw, 0.f) || !png->save(path)) LL_WARNS("WolfVR") << "eye dump: could not write " << path << LL_ENDL;
    }
    const LLVector3 eyes = avatarEyes();
    LL_INFOS("WolfVR") << "eye dump: " << ew << "x" << h << " per eye; eye offsets (head space, m) L " << hp.eye[0] << ","
                       << hp.eye[1] << "," << hp.eye[2] << " R " << hp.eye[3] << "," << hp.eye[4] << "," << hp.eye[5]
                       << "; windows (tan L,R,B,T) L " << hp.tan[0] << "," << hp.tan[1] << "," << hp.tan[2] << "," << hp.tan[3]
                       << " R " << hp.tan[4] << "," << hp.tan[5] << "," << hp.tan[6] << "," << hp.tan[7] << (hp.has_tan ? "" : " (not sent)")
                       << "; head centre " << gMap.base << " avatar eyes " << eyes << " (" << (gMap.base - eyes).length()
                       << " m lean); the desktop's own camera (mode " << (S32)gAgentCamera.getCameraMode() << ") would be at "
                       << gAgent.getPosAgentFromGlobal(gAgentCamera.calcCameraPositionTargetGlobal()) << ", "
                       << (gAgent.getPosAgentFromGlobal(gAgentCamera.calcCameraPositionTargetGlobal()) - gMap.base).length()
                       << " m from the eyes (not used in the headset)" << LL_ENDL;
    // [VR EYE OFFSCREEN 2026-11-07] the sharpness in numbers: pixels per degree at each eye's optical centre (where the
    // tangent is 0, d(tan)/d(angle) = 1 per radian), for the size each eye was really drawn at and the picture's
    if (hp.has_tan)
    {
        const S32 drawn = gEyeRect.active ? gEyeRect.over.getHeight() : 0;
        for (int e = 0; e < 2; ++e)
        {
            const F32* t = hp.tan + 4 * e;
            const F32 sx = t[1] - t[0], sy = t[3] - t[2];
            if (sx <= 0.f || sy <= 0.f) continue;
            LL_INFOS("WolfVR") << "eye dump: " << (e ? "right" : "left") << " eye drawn " << drawn << " px "
                               << (gEyeRect.offscreen ? "offscreen" : "in the window") << ", picture " << ew << " px; window "
                               << sx << " x " << sy << " (tan); centre px/deg drawn " << (F32)drawn / sx * DEG_TO_RAD
                               << " across, " << (F32)drawn / sy * DEG_TO_RAD << " up; picture " << (F32)ew / sx * DEG_TO_RAD
                               << " across, " << (F32)h / sy * DEG_TO_RAD << " up" << LL_ENDL;
        }
    }
}

// [VR READBACK 2026-11-04] Measured (scripts/wolfvr/e2e_stages.mjs): a picture used to wait in its pixel buffer until
// the capture two frames later collected it - two whole frames, 100-200 ms at the 10-20 frames a second of a busy
// region, the biggest single delay between the head moving and the headset showing it. Now the NEWEST read whose copy
// has finished is collected as soon as it has: right after it is issued (rarely done yet), and at the start of the next
// frame (pumpInput, the idle loop), by when the GPU has finished it. An older one still in flight is dropped for it.
void collectCapture(F64 wait_ms = 0.0)
{
    if (!captureReady() || !gCap.w || !gCap.h) return;
    if (gGLManager.mIsNativeVulkan)
    {
        if (wait_ms > 0.0)
        {
            int newest = -1;
            for (int i = 0; i < kSlots; ++i)
                if (gCap.order[i] > 0 && (newest < 0 || gCap.order[i] > gCap.order[newest])) newest = i;
            if (newest >= 0)
            {
                const F64 w0 = LLTimer::getTotalSeconds();
                const bool done = WolfVkNative::vrWaitCaptureSlot(newest, wait_ms);
                static F64 s_logged = 0;
                if (gDebugStats && w0 - s_logged > 2.0)
                {
                    s_logged = w0;
                    LL_INFOS("WolfVR") << llformat("VR readback wait: %.1f ms, %s, picture issued %.1f ms before",
                                                   (LLTimer::getTotalSeconds() - w0) * 1000.0,
                                                   done ? "done" : "not done",
                                                   (w0 - gCap.issued[newest]) * 1000.0) << LL_ENDL;
                }
            }
        }
        int best = -1;
        for (int i = 0; i < kSlots; ++i)
        {
            if (gCap.order[i] == 0) continue;
            bool failed = false;
            if (!WolfVkNative::vrPollCaptureSlot(i, failed))
            {
                if (failed) gCap.order[i] = 0;
                continue;
            }
            if (best < 0 || gCap.order[i] > gCap.order[best]) best = i;
        }
        if (best < 0) return;
        for (int i = 0; i < kSlots; ++i)
        {
            if (i != best && gCap.order[i] > 0 && gCap.order[i] < gCap.order[best])
            {
                WolfVkNative::vrDropCaptureSlot(i);
                gCap.order[i] = 0;
            }
        }
        const int old = best;
        const bool world = gCap.world;
        gCap.order[old] = 0;
        if (WolfVkNative::vrReadCaptureSlot(old, gCap.buf, gCap.dbuf))
        {
            const F64 ms = (LLTimer::getTotalSeconds() - gCap.issued[old]) * 1000.0;
            gCap.pose[old].t_collect = wolfvr::clockMs();
            if (world) maybeDumpEyes(gCap.buf, gCap.w, gCap.h, gCap.pose[old]);
            if (!world || !gCap.has_depth[old]) gCap.dbuf.clear();
            if (world) WolfVRStream::submitWorldFrame(gCap.buf, gCap.pose[old], ms, gCap.dbuf,
                                                      gCap.dbuf.empty() ? 0 : gCap.dw,
                                                      gCap.dbuf.empty() ? 0 : gCap.dh,
                                                      gCap.znear[old], gCap.zfar[old]);
            else WolfVRStream::submitFrame(gCap.buf, ms);
        }
        return;
    }
    if (wait_ms > 0.0)
    {
        // [VR READBACK WAIT 2026-11-09] wait (at most wait_ms) for the newest picture's copy; see displayFrame
        int newest = -1;
        for (int i = 0; i < kSlots; ++i)
            if (gCap.fence[i] && (newest < 0 || gCap.order[i] > gCap.order[newest])) newest = i;
        if (newest >= 0)
        {
            const F64 w0 = LLTimer::getTotalSeconds();
            const GLenum r = glClientWaitSync(gCap.fence[newest], 0, (GLuint64)(wait_ms * 1000000.0));
            static F64 s_logged = 0;   // debug only (WolfVRDebugStats): what the wait did, every 2 s at most
            if (gDebugStats && w0 - s_logged > 2.0)
            {
                s_logged = w0;
                LL_INFOS("WolfVR") << llformat("VR readback wait: %.1f ms, %s, picture issued %.1f ms before", (LLTimer::getTotalSeconds() - w0) * 1000.0,
                                               r == GL_TIMEOUT_EXPIRED ? "not done" : "done", (w0 - gCap.issued[newest]) * 1000.0) << LL_ENDL;
            }
        }
    }
    int best = -1;
    for (int i = 0; i < kSlots; ++i)
    {
        if (!gCap.fence[i]) continue;
        const GLenum r = glClientWaitSync(gCap.fence[i], 0, 0);
        if (r == GL_WAIT_FAILED) { glDeleteSync(gCap.fence[i]); gCap.fence[i] = nullptr; continue; }
        if (r == GL_TIMEOUT_EXPIRED) continue;
        if (best < 0 || gCap.order[i] > gCap.order[best]) best = i;
    }
    if (best < 0) return;
    for (int i = 0; i < kSlots; ++i)
    {
        // older than the one collected: never wanted any more (a newer picture is ready)
        if (i != best && gCap.fence[i] && gCap.order[i] < gCap.order[best]) { glDeleteSync(gCap.fence[i]); gCap.fence[i] = nullptr; }
    }
    const int old = best;
    const bool world = gCap.world;
    GLint pack = 0;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    glDeleteSync(gCap.fence[old]);
    gCap.fence[old] = nullptr;
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, gCap.pbo[old]);
        const size_t bytes = (size_t)gCap.w * gCap.h * 4;
        if (const void* p = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)bytes, GL_MAP_READ_BIT))
        {
            gCap.buf.resize(bytes);
            std::memcpy(gCap.buf.data(), p, bytes);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            const F64 ms = (LLTimer::getTotalSeconds() - gCap.issued[old]) * 1000.0;
            gCap.pose[old].t_collect = wolfvr::clockMs();   // [VR STAGES]
            if (world) maybeDumpEyes(gCap.buf, gCap.w, gCap.h, gCap.pose[old]);
            gCap.dbuf.clear();
            if (world && gCap.has_depth[old])
            {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, gCap.dpbo[old]);
                const size_t dbytes = (size_t)gCap.dw * gCap.dh * 4;
                if (const void* d = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)dbytes, GL_MAP_READ_BIT))
                {
                    gCap.dbuf.resize((size_t)gCap.dw * gCap.dh);
                    std::memcpy(gCap.dbuf.data(), d, dbytes);
                    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                }
            }
            if (world) WolfVRStream::submitWorldFrame(gCap.buf, gCap.pose[old], ms, gCap.dbuf, gCap.dbuf.empty() ? 0 : gCap.dw,
                                                      gCap.dbuf.empty() ? 0 : gCap.dh, gCap.znear[old], gCap.zfar[old]);
            else WolfVRStream::submitFrame(gCap.buf, ms);
        }
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
}

// Big screen: the whole window, letterboxed. 3D: the centre square, drawn for gFramePose.
void captureInto(bool world)
{
    if (!gViewerWindow) return;
    if (world ? !WolfVRStream::worldWanted() : !WolfVRStream::bigScreenWanted()) return;
    U32 w = 0, h = 0;
    WolfVRStream::frameSize(w, h);
    if (!w || !h) return;
    // [VR STEREO] The right eye only finishes a picture whose left half was drawn this frame.
    const bool stereo = world && gEye >= 0;
    if (stereo && w != 2 * h) return;   // the stream is switching size: wait for the new picture size
    if (stereo && gEye == 1 && !gCap.eye0) return;
    // [VR EYE OFFSCREEN 2026-11-07] an offscreen eye whose target is not bound was drawn nowhere this capture can read
    // (the world view is then bigger than the window): no picture rather than a wrong one
    const bool from_eye = world && gEyeBound;
    if (world && gEyeRect.active && gEyeRect.offscreen && !from_eye) return;
    // At most 75 pictures a second (the stream is 60): a viewer running faster does not need to copy every frame.
    const F64 now = LLTimer::getTotalSeconds();
    if (!(stereo && gEye == 1))
    {
        if (now - gCap.last < 1.0 / 75.0) return;
        gCap.last = now;
    }
    if (w != gCap.w || h != gCap.h || world != gCap.world)
    {
        if (!makeGl(w, h)) return;
        gCap.world = world;
        gCap.last = now;
    }
    const S32 ww = gViewerWindow->getWindowWidthRaw(), wh = gViewerWindow->getWindowHeightRaw();
    if (ww <= 0 || wh <= 0) return;
    const bool refit = ww != gCap.win_w || wh != gCap.win_h;
    if (refit || world) fitWindow(ww, wh);   // 3D: the world view can change without the window changing (docking)

    static LLCachedControl<bool> send_depth(gSavedSettings, "WolfVRDepth", true);
    if (gGLManager.mIsNativeVulkan)
    {
        const bool want_depth = world && gCrop.on && gCap.dw && gCap.depth_ok && send_depth && gPipeline.mRT;
        S32 ds_src[4] = { 0, 0, 0, 0 };
        S32 depth_half = 0, depth_eye_x = 0;
        LLRenderTarget* ds_rt = nullptr;
        if (want_depth)
        {
            ds_rt = &gPipeline.mRT->deferredScreen;
            const LLRect wv = gViewerWindow->getWorldViewRectRaw();
            const F32 sx = (F32)ds_rt->getWidth() / (F32)llmax(1, wv.getWidth());
            const F32 sy = (F32)ds_rt->getHeight() / (F32)llmax(1, wv.getHeight());
            depth_half = stereo ? (S32)gCap.dw / 2 : (S32)gCap.dw;
            depth_eye_x = stereo ? gEye * depth_half : 0;
            ds_src[0] = ll_round((gSrc[0] - wv.mLeft) * sx);
            ds_src[1] = ll_round((gSrc[1] - wv.mBottom) * sy);
            ds_src[2] = ll_round((gSrc[2] - wv.mLeft) * sx);
            ds_src[3] = ll_round((gSrc[3] - wv.mBottom) * sy);
        }
        if (stereo && gEye == 0)
        {
            bool unused_depth = false;
            gCap.eye0 = WolfVkNative::vrBlitCapture(from_eye ? &gEyeTarget : nullptr, gSrc,
                                                    gCap.x0, gCap.y0, gCap.x1, gCap.y1, refit,
                                                    ds_rt, ds_src, depth_eye_x, depth_half,
                                                    /*queue_readback=*/false, -1, unused_depth);
            return;
        }
        gCap.eye0 = false;
        const int slot = gCap.next;
        gCap.next = (gCap.next + 1) % kSlots;
        if (gCap.order[slot] > 0)
        {
            WolfVkNative::vrDropCaptureSlot(slot);
            gCap.order[slot] = 0;
        }
        bool has_depth = false;
        if (!WolfVkNative::vrBlitCapture(from_eye ? &gEyeTarget : nullptr, gSrc,
                                         gCap.x0, gCap.y0, gCap.x1, gCap.y1, refit,
                                         ds_rt, ds_src, depth_eye_x, depth_half,
                                         /*queue_readback=*/true, slot, has_depth))
        {
            return;
        }
        gCap.has_depth[slot] = has_depth;
        gCap.znear[slot] = gCrop.zn;
        gCap.zfar[slot] = gCrop.zf;
        gCap.issued[slot] = now;
        gCap.order[slot] = ++gCap.issues;
        gCap.pose[slot] = gFramePose;
        gCap.pose[slot].t_frame = gStamp.frame;
        gCap.pose[slot].t_eye0 = stereo ? gStamp.eye0 : 0.0;
        gCap.pose[slot].t_issue = wolfvr::clockMs();
        collectCapture();
        return;
    }

    // Keep the viewer's GL state as we found it.
    GLint read_fb = 0, draw_fb = 0, pack = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &pack);
    const GLboolean srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (srgb) glDisable(GL_FRAMEBUFFER_SRGB);       // copy the pixels as they are on screen
    if (scissor) glDisable(GL_SCISSOR_TEST);

    // [VR BIG SCREEN VULKAN 2026-11-09] Vulkan mode: the window's composite rebuilt in GL (composeVkBigScreen); 0 = back buffer
    const GLuint vk_big = (!world && WolfVkBridge::isActive()) ? composeVkBigScreen(ww, wh) : 0;
    // 1. back buffer -> picture texture, scaled, upside down (so the read below comes out top row first)
    // [VR EYE OFFSCREEN] or the eye's own target, the same size as the picture's eye: copied 1:1
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from_eye ? gEyeTarget.getFBO() : vk_big);
    glReadBuffer((from_eye || vk_big) ? GL_COLOR_ATTACHMENT0 : GL_BACK);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gCap.fbo);
    if (refit)
    {
        GLfloat cc[4];
        glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);   // the letterbox bars
        glClearColor(cc[0], cc[1], cc[2], cc[3]);
    }
    glBlitFramebuffer(gSrc[0], gSrc[1], gSrc[2], gSrc[3], gCap.x0, gCap.y1, gCap.x1, gCap.y0, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    // [VR DEPTH 2026-11-04] this eye's depth into its half of the depth grid (bottom row first, as GL keeps it; the
    // stream flips it). The scene's depth buffer is the same size as the window here (deferredScreen is allocated at
    // the window's size, LLPipeline::allocateScreenBuffer), scaled in case it is not.
    if (world && gCrop.on && gCap.dw && gCap.dfbo && send_depth)
    {
        LLRenderTarget& ds = gPipeline.mRT->deferredScreen;
        // [VR RENDER SIZE] deferredScreen is the size of the WORLD VIEW (LLPipeline::resizeScreenTexture), which is the
        // eye's square while in VR 3D Mode: window pixels -> its pixels through the world view rectangle
        const LLRect wv = gViewerWindow->getWorldViewRectRaw();
        const F32 sx = (F32)ds.getWidth() / (F32)llmax(1, wv.getWidth()), sy = (F32)ds.getHeight() / (F32)llmax(1, wv.getHeight());
        const S32 half = stereo ? (S32)gCap.dw / 2 : (S32)gCap.dw;   // the centre view has the whole grid
        const S32 eye_x = stereo ? gEye * half : 0;
        matchDepthFormat(ds.getDepth(), ds.getWidth(), ds.getHeight());   // [VR DEPTH FORMAT 2026-11-09]
        if (!gCap.depth_checked) while (glGetError() != GL_NO_ERROR) {}   // once: start the check clean
        glBindFramebuffer(GL_READ_FRAMEBUFFER, ds.getFBO());
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gCap.dfbo);
        glBlitFramebuffer(ll_round((gSrc[0] - wv.mLeft) * sx), ll_round((gSrc[1] - wv.mBottom) * sy), ll_round((gSrc[2] - wv.mLeft) * sx),
                          ll_round((gSrc[3] - wv.mBottom) * sy),
                          eye_x, 0, eye_x + half, (GLint)gCap.dh, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        if (!gCap.depth_checked)
        {
            // once: a depth blit the driver refuses (formats not matching after all) means no depth, never wrong depth
            gCap.depth_checked = true;
            gCap.depth_ok = glGetError() == GL_NO_ERROR;
            if (!gCap.depth_ok) LL_WARNS("WolfVR") << "3D Mode: the scene's depth could not be copied; pictures go without it" << LL_ENDL;
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gCap.fbo);
    }

    if (stereo && gEye == 0)
    {
        // [VR STEREO] left half done; the right eye's pass reads the whole picture back
        gCap.eye0 = true;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
        if (read_fb == 0) glReadBuffer(GL_BACK);
        if (srgb) glEnable(GL_FRAMEBUFFER_SRGB);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        return;
    }
    gCap.eye0 = false;

    // 2. picture texture -> pixel buffer, without waiting
    const int slot = gCap.next;
    gCap.next = (gCap.next + 1) % kSlots;
    if (gCap.fence[slot])
    {
        // Still not collected after kSlots frames: the GPU is behind. Drop the old one rather than wait for it.
        glDeleteSync(gCap.fence[slot]);
        gCap.fence[slot] = nullptr;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, gCap.fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, gCap.pbo[slot]);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, (GLsizei)gCap.w, (GLsizei)gCap.h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gCap.has_depth[slot] = world && gCrop.on && gCap.dw && gCap.dfbo && gCap.depth_ok && send_depth;
    if (gCap.has_depth[slot])
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, gCap.dfbo);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, gCap.dpbo[slot]);
        glReadPixels(0, 0, (GLsizei)gCap.dw, (GLsizei)gCap.dh, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        gCap.znear[slot] = gCrop.zn;
        gCap.zfar[slot] = gCrop.zf;
    }
    gCap.fence[slot] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    gCap.issued[slot] = now;
    gCap.order[slot] = ++gCap.issues;
    gCap.pose[slot] = gFramePose;
    gCap.pose[slot].t_frame = gStamp.frame;   // [VR STAGES]
    gCap.pose[slot].t_eye0 = stereo ? gStamp.eye0 : 0.0;
    gCap.pose[slot].t_issue = wolfvr::clockMs();

    // 3. [VR READBACK 2026-11-04] start the copy now, and collect whatever has finished (collectCapture)
    glFlush();
    collectCapture();

    glBindBuffer(GL_PIXEL_PACK_BUFFER, (GLuint)pack);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
    if (read_fb == 0) glReadBuffer(GL_BACK);
    if (srgb) glEnable(GL_FRAMEBUFFER_SRGB);
    if (scissor) glEnable(GL_SCISSOR_TEST);
}

}

void applyEvents(const std::vector<wolfvr::InputEvent>& events);

namespace
{
// [VR WORLD POINTER 2026-11-04] Between frames the camera is the head as it was last drawn (the head centre, its axes,
// the symmetric view): the headset's pointer is projected with it and the viewer's picks (pickImmediate in the idle
// loop's hover and clicks, the queued picks at the start of display()) see the world from the same place.
void setPickCamera()
{
    if (!gMap.valid) return;
    LLViewerCamera* cam = LLViewerCamera::getInstance();
    LLVector3 at = headToAgent(gMap, 0.f, 0.f, -1.f), lft = headToAgent(gMap, -1.f, 0.f, 0.f), u = headToAgent(gMap, 0.f, 1.f, 0.f);
    at.normVec(); lft.normVec(); u.normVec();
    cam->setAxes(at, lft, u);
    cam->setOrigin(gMap.base);
    cam->setViewNoBroadcast(gMap.view);
}
}

// [VR LEAN 2026-11-04] Paul: "If you need to pause the main viewer's screen while in VR you can do that". In VR 3D Mode
// (WolfVRPauseDesktop, on by default) the desktop window is not drawn or shown: no UI pass, no swap, except one
// ordinary frame every few seconds so the window is never a dead, frozen one. Big Screen Mode always draws it (it IS
// the stream). gPaused is decided once per frame in displayFrame.
bool uiSkipped() { return gEye == 0 || gPaused; }
bool secondEye() { return gEye == 1; }

// [VR NAME TAGS 2026-11-13] Paul: "in 3d vr mode there are no character names above avatars or voice dots". The
// avatars' name tags (LLHUDNameTag, made by LLVOAvatar::idleUpdateNameTag), the voice dots (LLVoiceVisualizer, an
// LLHUDEffect, LLVOAvatar::idleUpdateVoiceVisualizer), prims' hover text (LLHUDText) and effect beams are all
// LLHUDObjects, drawn by LLHUDObject::renderAll in render_ui's UI pass (llviewerdisplay.cpp "ui hudobjects"), in the
// world with the camera's pixel vectors (LLHUDNameTag::renderText: LLViewerCamera::getPixelVectors, draw3D,
// hud_render_text). The headset's world picture is taken BEFORE that pass (captureWorld, straight after
// renderFinalize), the left eye's pass stops there (uiSkipped), and the headset's HUDs layer has only the HUD
// attachments and the 2D UI (captureLayer: render_hud_attachments, render_ui_2d) - so no eye ever had them.
// Now each eye's pass draws them into its own picture just before it is taken, with that eye's camera: each tag sits at
// its own place in the world (above the head), seen from each eye, so it has true stereo depth and is hidden behind
// walls by the eye's own depth (renderFinalize writes the scene's depth into the target, pipeline.cpp:9552 with
// postDeferredNoDoFF.glsl:91 gl_FragDepth; the eye target has a depth buffer, eyeTargetFor; and
// LLHUDNameTag::render tests against it, llhudnametag.cpp:231). One draw per eye - the HUD objects only, no extra pass.
// The same in Vulkan mode: the headset's world picture is still OpenGL's own copy of the bound eye target
// (captureInto(true); only Big Screen composes the Vulkan window, composeVkBigScreen), drawn and depth-tested by GL as
// above; the alpha the tags' blend leaves in that picture is not sent (the video is RGB, wolfvrpipe_video.cpp writes
// alpha 255), and in the Vulkan window's composite the world layer's alpha is not used (wolfvkscene.cpp:1228-1229).
// Only head-camera passes draw here (gCameraOverridden); the desktop's own frames keep the stock order, the tags after
// the HUD attachments.
// Their size is the desktop's in pixels (font line height), so in the headset about as big as on the desktop screen
// at the eye picture's pixels a degree (WolfVRStream::frameSize: the eye's square over its tangent window). Every
// setting is the resident's own: names shown / fading / own name (RenderName, RenderNameShowSelf, AvatarNameTagMode),
// voice dots (VoiceVisualizerEnabled, FSShowMyOwnVoiceVisualizer), bubble opacity; and one's own tag and dot are left
// out in first person (firstPerson), as in mouselook.
bool drawHudObjectsInEye()
{
    // the head camera is this pass's (applyHeadCamera gives the camera back for a snapshot's display(); reflection probes
    // never reach render_ui), and the UI is on - the same switch render_ui's own HUD-object draw has
    // (llviewerdisplay.cpp RENDER_DEBUG_FEATURE_UI)
    if (!gCameraOverridden || gDisconnected ||
        !gPipeline.hasRenderDebugFeatureMask(LLPipeline::RENDER_DEBUG_FEATURE_UI))
        return false;
    {
        // Source: llviewerdisplay.cpp render_ui - the state its UI pass sets before LLHUDObject::renderAll
        LLGLSDefault gls_default;
        LLGLSUIDefault gls_ui;
        gPipeline.disableLights();
        LLHUDObject::renderAll();
    }
    // (The tags' layout - which are visible, their LOD, the overlap push-apart - is made once a frame in the LEFT eye's
    // pass, llviewerdisplay.cpp LLHUDObject::updateAll; the right eye, 6.4 cm away, sees the same tag world-placed, so
    // between the eyes a tag shifts only by its own disparity. LLHUDNameTag::updateAll's "camera still" test for that
    // push-apart uses the avatar's speed in VR, not the head's: see there.)
    // one line per 3D session, 5 s in (the tags are made by the idle loop), so the eye draw can be seen in the log
    if (!gHudLogged && LLTimer::getTotalSeconds() - gHudSince >= 5.0)
    {
        gHudLogged = true;
        S32 shown = 0, own = 0;   // (not `tags`: LL_INFOS declares its own `tags` array, llerror.h:400)
        for (LLCharacter* c : LLCharacter::sInstances)
        {
            LLVOAvatar* av = dynamic_cast<LLVOAvatar*>(c);
            if (!av || av->isDead() || av->mNameText.isNull() || !av->mNameText->isVisible() || av->mNameText->getHidden()) continue;
            ++shown;
            if (av->isSelf()) ++own;
        }
        // where one's own tag's anchor lands on this eye's picture (0..1 across from the left, 0..1 down from the top), with
        // this pass's own matrices - the place the e2e test (e2e_vrnametags.mjs) looks for the tag's pixels
        std::string at;
        if (own && gEye >= 0 && gGLViewport[2] > 0 && gGLViewport[3] > 0)
        {
            const LLVector3 tag = gAgent.getPosAgentFromGlobal(gAgentAvatarp->mNameText->getPositionGlobal());
            const glm::vec3 win = glm::project(glm::vec3(tag.mV[0], tag.mV[1], tag.mV[2]), get_current_modelview(),
                                               get_current_projection(), glm::make_vec4(gGLViewport));
            at = llformat(", own tag at %.3f,%.3f of the %s eye", (win.x - (F32)gGLViewport[0]) / (F32)gGLViewport[2],
                          1.f - (win.y - (F32)gGLViewport[1]) / (F32)gGLViewport[3], gEye ? "right" : "left");
        }
        LL_INFOS("WolfVR") << "VR 3D: name tags, hover text and voice dots drawn in the " << (gEye >= 0 ? "eyes" : "view")
                           << ": " << shown << " name tags shown (own " << own << ")" << (firstPerson() ? ", first person" : "")
                           << at << LL_ENDL;
    }
    return true;
}

// the same test displayFrame's `hiding` uses (world && hide_me && an avatar): the avatar is not drawn in the headset
// then, so its tag and dot go with it - and not before the first head pose, when the headset still shows nothing
bool firstPerson()
{
    static LLCachedControl<bool> hide_me(gSavedSettings, "WolfVRHideAvatar", false);
    return hide_me && LLStartUp::getStartupState() == STATE_STARTED && !gDisconnected && WolfVRStream::worldWanted() &&
           WolfVRStream::headPose().valid && isAgentAvatarValid();
}
bool stereoEye() { return gEye >= 0; }
bool headCamera() { return gCameraOverridden; }

// [VR CAMERA CONTROLS 2026-11-07] (see gView) The Camera Controls window's held inputs, as LLAgentCamera::updateCamera
// reads them (llagentcamera.cpp:1405-1442, each "key" 0..1, the + one minus the - one), for dt seconds. In VR 3D Mode
// they move the headset's anchor and the caller drops them; otherwise false and the desktop camera takes them as always.
bool cameraKeys(F32 orbit_up, F32 orbit_left, F32 orbit_in, F32 pan_in, F32 pan_left, F32 pan_up, F32 dt)
{
    static bool s_moving = false;
    if (!gCameraOverridden || !gMap.valid) { s_moving = false; return false; }
    const bool moving = orbit_up != 0.f || orbit_left != 0.f || orbit_in != 0.f || pan_in != 0.f || pan_left != 0.f || pan_up != 0.f;
    if (!moving)
    {
        if (s_moving) gViewLog = "move ended";
        s_moving = false;
        return true;
    }
    s_moving = true;
    gViewMovedThisSession = true;   // [VR CAMERA ON EXIT] (pumpInput)
    if (orbit_left != 0.f)
    {
        const F32 a = orbit_left * kOrbitRate * dt;   // + = left, as LLAgentCamera::cameraOrbitAround and the stick's turn
        if (onVehicle())
        {
            gRig.vehOff += a;
        }
        else
        {
            gRig.fwd.rotVec(a, LLVector3::z_axis);
            gRig.fwd.mV[VZ] = 0.f;
            gRig.fwd.normVec();
        }
    }
    gView.up = llclamp(gView.up + (orbit_up + pan_up) * kNudgeRate * dt, -kNudgeUp, kNudgeUp);
    gView.fwd = llclamp(gView.fwd + pan_in * kNudgeRate * dt, -kNudgeFlat, kNudgeFlat);
    gView.left = llclamp(gView.left + pan_left * kNudgeRate * dt, -kNudgeFlat, kNudgeFlat);
    // zoom in: closer by its own distance per second at full key, as the desktop's orbit-in (llagentcamera.cpp:1417-1425)
    if (orbit_in != 0.f) gView.zoom = llclamp(gView.zoom * std::exp(-orbit_in * dt), kZoomMin, kZoomMax);
    return true;
}

// [VR CAMERA CONTROLS] the zoom slider (0 = all the way out, 1 = all the way in): the fraction <-> slider rules are the
// desktop's (llagentcamera.cpp:800 getCameraZoomFraction, :848 setCameraZoomFraction)
bool cameraZoomSlider(F32& value)
{
    if (!gCameraOverridden || !gMap.valid) return false;
    value = clamp_rescale(gView.zoom, kZoomMin, kZoomMax, 1.f, 0.f);
    return true;
}

bool setCameraZoomSlider(F32 value)
{
    if (!gCameraOverridden || !gMap.valid) return false;
    gView.zoom = llclamp(rescale(value, 0.f, 1.f, kZoomMax, kZoomMin), kZoomMin, kZoomMax);
    gViewLog = "zoom slider";
    gViewMovedThisSession = true;   // [VR CAMERA ON EXIT]
    return true;
}

// [VR CAMERA CONTROLS] a camera preset was chosen (LLFloaterCamera::switchToPreset, after it loaded the preset): the
// default place again, looking at the avatar from the preset's side - its camera offset (avatar frame: +X ahead, +Y
// left; Rear -3,0 / Front 2.2,0 / Side -1,0.7, app_settings/camera/*.xml) seen from the camera, i.e. the rig faces -offset.
void cameraPreset()
{
    if (!gCameraOverridden || !gMap.valid) return;
    resetView();
    const LLVector3 off = gAgentCamera.getCameraOffsetInitial();
    const F32 a = (off.mV[VX] * off.mV[VX] + off.mV[VY] * off.mV[VY]) > 1e-4f ? std::atan2(-off.mV[VY], -off.mV[VX]) : 0.f;
    if (onVehicle())
    {
        gRig.vehOff = a;
    }
    else
    {
        gRig.fwd = avatarHeading();
        gRig.fwd.rotVec(a, LLVector3::z_axis);
        gRig.fwd.mV[VZ] = 0.f;
        gRig.fwd.normVec();
    }
    gViewLog = "preset";
}

// [VR CAMERA BACK 2026-11-09] Paul (Quest 3, 15:36-15:40Z): "I used the camera move then flew then landed then tried to
// see the floaters - and I couldn't see them in VR because they were on the ground with my avatar but my camera was
// still in the air" (his log: the VR camera controls left the view 4.86 m up and nothing brought it back). On the desktop
// the camera rejoins the avatar as soon as it moves: LLAgent::moveAt / moveLeft / moveUp / moveYaw call
// LLAgentCamera::resetView(true, false, true), which (FSResetCameraOnMovement, on by default) clears the pan and orbit
// (resetPanDiff, resetOrbitDiff). This is called from there, in the same place, so the headset's view does the same:
// the camera controls' moves (gView fwd / left / up) go back to 0. Kept, as the desktop keeps them: the zoom (the desktop's
// mCameraZoomFraction is not reset by resetView) and the rig's heading - in VR the orbit-left and the right stick's
// comfort turn share it, and snapping it back would swing the world round the resident (the nausea rule, buildMap).
void cameraReset()
{
    if (!gCameraOverridden || !gMap.valid) return;
    if (gView.fwd == 0.f && gView.left == 0.f && gView.up == 0.f) return;   // nothing to undo (called every frame of a walk)
    gView.fwd = gView.left = gView.up = 0.f;
    gViewLog = "the avatar moved: back to the avatar";
}
// [VR SHARED CULL 2026-11-04] The eyes are 6.4 cm apart and the left eye is culled with the smallest SYMMETRIC frustum
// that holds its window (applyHeadCamera), which on a headset whose eyes mirror each other also holds the right eye's
// window: what the left eye's cull and state sort found is what the right eye sees, less a 6.4 cm sliver at the far
// edge. So the right eye's pass draws those lists again from its own position instead of culling and sorting the whole
// region a second time (the main thread's work per eye, measured by e2e_stages.mjs). WolfVRShareCull off: as before.
// [VR SHADOWS 2026-11-04] The sun's shadow maps drawn every Nth VR 3D frame (WolfVRShadowEvery), kept in between with
// matrices remade for this frame's eye (LLPipeline::wolfVRReuseSunShadow): the shadow passes draw the scene once per
// cascade and were the largest single part of the left eye's time (measured, e2e_stages.mjs). Never outside VR 3D Mode.
bool reuseShadowsThisFrame()
{
    static LLCachedControl<U32> every(gSavedSettings, "WolfVRShadowEvery", 1);
    if (gEye != 0 || every <= 1) return false;
    static U32 s_n = 0;
    return (++s_n % every) != 0;
}

bool shareCull()
{
    static LLCachedControl<bool> share(gSavedSettings, "WolfVRShareCull", true);
    return gEye == 1 && share;
}

// [VR SPEED 2026-11-05] (gParts above) A named piece of the frame; nested pieces are timed on their own as well.
void subPart(const char* name, bool start)
{
    if (gParts.since <= 0) return;   // only while counting (a headset in VR 3D Mode)
    const F64 now = LLTimer::getTotalSeconds();
    if (start) { gParts.sub_t0[name] = now; return; }
    auto it = gParts.sub_t0.find(name);
    if (it == gParts.sub_t0.end() || it->second <= 0) return;
    gParts.sub[name] += now - it->second;
    it->second = 0;
}

// [VR FRAME PARTS 2026-11-05] (gParts above) The parts of the main loop outside displayFrame.
void framePart(FramePart part, bool start)
{
    const int k = part == FramePart::Idle ? 0 : 1;
    const F64 now = LLTimer::getTotalSeconds();
    if (start) { gParts.part_t0[k] = now; return; }
    if (gParts.part_t0[k] <= 0) return;
    (k ? gParts.probes : gParts.idle) += now - gParts.part_t0[k];
    gParts.part_t0[k] = 0;
}

namespace
{
void resetParts(FrameParts& p, F64 now)
{
    p.since = now;
    p.period = p.idle = p.eye0 = p.eye1 = p.layer = p.probes = 0;
    p.sub.clear();
    p.sub_t0.clear();
    p.n = 0;
    p.lag.clear();
}

// the GPU's timestamps that have come back (never waits): when it finished each frame's eyes, on the CPU's clock
void partsGpuCollect()
{
    if (gGLManager.mIsNativeVulkan) return;
    FrameParts& p = gParts;
    for (int i = 0; i < FrameParts::kQ; ++i)
    {
        if (!p.q_live[i]) continue;
        GLuint64 avail = 0;
        glGetQueryObjectui64v(p.q[i], GL_QUERY_RESULT_AVAILABLE, &avail);
        if (!avail) continue;
        GLuint64 t = 0;
        glGetQueryObjectui64v(p.q[i], GL_QUERY_RESULT, &t);   // nanoseconds (GL 3.3 core, ARB_timer_query)
        p.q_live[i] = false;
        const F64 done = (F64)t * 1e-9 + p.q_off[i];
        if (p.lag.size() < 4096) p.lag.push_back((F32)((done - p.q_cpu[i]) * 1000.0));
    }
}

// a timestamp after this frame's eyes: glQueryCounter records the GPU's time when everything before it has been done;
// glGetInteger64v(GL_TIMESTAMP) is the GPU's clock now, so their difference from the CPU's clock gives the lag
void partsGpuMark()
{
    if (gGLManager.mIsNativeVulkan) return;
    FrameParts& p = gParts;
    if (!p.q[0]) glGenQueries(FrameParts::kQ, p.q);
    const int i = p.q_next;
    if (p.q_live[i]) return;   // not back after kQ frames: skip a mark rather than wait
    p.q_next = (i + 1) % FrameParts::kQ;
    GLint64 gpu_now = 0;
    glGetInteger64v(GL_TIMESTAMP, &gpu_now);
    const F64 cpu_now = LLTimer::getTotalSeconds();
    glQueryCounter(p.q[i], GL_TIMESTAMP);
    p.q_off[i] = cpu_now - (F64)gpu_now * 1e-9;
    p.q_cpu[i] = cpu_now;
    p.q_live[i] = true;
}

// the start of each frame: the period since the last one, and once every 30 s the summary line
bool gPartsDesktop = false;   // [W114-VULKAN 2026-11-27] counting on the desktop (WolfFramePartsLog), not a headset
void partsFrameStart(bool counting, F64 now)
{
    FrameParts& p = gParts;
    if (!counting)
    {
        resetParts(p, 0);
        p.last_frame = now;
        return;
    }
    if (p.since > 0 && p.last_frame > 0)
    {
        p.period += now - p.last_frame;
        p.n++;
    }
    p.last_frame = now;
    if (p.since <= 0) { resetParts(p, now); return; }   // the first counted frame: the window starts
    partsGpuCollect();
    if (now - p.since < 30.0 || !p.n) return;
    const F64 k = 1000.0 / p.n;
    std::string lag = "not measured";
    if (!p.lag.empty())
    {
        std::vector<F32> v = p.lag;
        std::sort(v.begin(), v.end());
        lag = llformat("%.0f ms (p95 %.0f)", v[v.size() / 2], v[std::min(v.size() - 1, (size_t)((double)v.size() * 0.95))]);
    }
    const F64 other = p.period - p.idle - p.eye0 - p.eye1 - p.probes;
    LL_INFOS("WolfVR") << llformat(gPartsDesktop ? "DESKTOP frame parts: %.1f frames/s; per frame (main thread, ms) idle loop %.1f, display %.1f, "
                                                 "(unused %.1f, HUD layer %.1f), reflection probes %.1f, other %.1f; GPU done after the CPU by %s"
                                                 : "VR frame parts: %.1f frames/s; per frame (main thread, ms) idle loop %.1f, left eye %.1f, "
                                   "right eye %.1f (HUD layer %.1f of it), reflection probes %.1f, other %.1f; GPU done after the "
                                   "CPU by %s",
                                   p.n / p.period, p.idle * k, p.eye0 * k, p.eye1 * k, p.layer * k, p.probes * k, other * k,
                                   lag.c_str())
                       << LL_ENDL;
    // [VR SPEED 2026-11-05] the biggest named pieces (subPart), ms per frame, largest first
    if (!p.sub.empty())
    {
        std::vector<std::pair<F64, const char*>> v;
        for (const auto& [name, t] : p.sub) v.emplace_back(t * k, name);
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::string line;
        for (size_t i = 0; i < v.size() && i < 30; ++i) line += llformat("%s%s %.1f", i ? ", " : "", v[i].second, v[i].first);
        LL_INFOS("WolfVR") << (gPartsDesktop ? "DESKTOP frame pieces (ms per frame): " : "VR frame pieces (ms per frame): ") << line << LL_ENDL;
    }
    resetParts(p, now);
}
}

// [VR STEREO 2026-11-04] The frame, mono or one pass per eye. The left eye is a whole display() whose picture goes only
// to the headset (swap() does not show it: gDisplaySwapBuffers false, the way a tiled snapshot renders, and render_ui
// stops after the world, uiSkipped); the right eye is the ordinary frame that is shown on the desktop. Each eye is a
// full render - culling, shadows, sky, water, glow - from its own position, so all of it is right for that eye.
void displayFrame()
{
    static bool s_read = false;
    if (!s_read) { s_read = true; gDebugStats = gSavedSettings.getBOOL("WolfVRDebugStats"); }
    static LLCachedControl<bool> pause_desktop(gSavedSettings, "WolfVRPauseDesktop", true);
    U32 w = 0, h = 0;
    WolfVRStream::frameSize(w, h);
    const bool world = LLStartUp::getStartupState() == STATE_STARTED && !gDisconnected && WolfVRStream::worldWanted() &&
                       WolfVRStream::headPose().valid;
    const bool stereo = world && w && w == 2 * h;
    // the desktop: paused in 3D Mode, with one real frame every 3 s; and while paused nothing waits for the screen's
    // refresh any more, so the frames are paced here to the stream's 60 a second rather than run flat out
    static F64 s_last_shown = 0, s_last_frame = 0;
    const F64 now0 = LLTimer::getTotalSeconds();
    const bool show_now = now0 - s_last_shown >= 3.0;
    gPaused = world && pause_desktop && !show_now;
    if (!gPaused) s_last_shown = now0;
    if (gPaused)
    {
        const F64 wait = 1.0 / 60.0 - (now0 - s_last_frame);
        if (wait > 0.0005) ms_sleep((U32)(wait * 1000.0));
    }
    s_last_frame = LLTimer::getTotalSeconds();
    const F64 t0 = s_last_frame;
    // [W114-VULKAN 2026-11-27] WolfFramePartsLog: the same frame parts on the desktop (no headset), every 30 s - Paul: "the frame
    // rate is right down"; the sky diagnostic showed ~23 ms a frame of CPU outside the sky and outside Vulkan's own recording
    static LLCachedControl<bool> s_partsDesktop(gSavedSettings, "WolfFramePartsLog", false,
        "Log the main loop's frame parts (idle loop, display, named pieces) every 30 s on the desktop too");
    static LLCachedControl<bool> s_logRate(gSavedSettings, "WolfLogFrameRate", false);
    const bool vrCounting = world && stereo && WolfVRStream::headsetInVR();
    gPartsDesktop = !vrCounting && (s_partsDesktop || s_logRate) && LLStartUp::getStartupState() == STATE_STARTED && !gDisconnected;
    partsFrameStart(vrCounting || gPartsDesktop, t0);   // [VR FRAME PARTS]
    gStamp.frame = wolfvr::clockMs();   // [VR STAGES]
    gStamp.eye0 = 0;
    F64 t1 = t0;
    if (world) setPickCamera();   // the queued picks (display(): performPick) from the head, as the hover ones were
    // [VR VIEW 2026-11-04] "Hide my avatar": not drawn while the headset is in VR 3D Mode - the stock switches mouselook
    // uses (LLAgent::setShowAvatar -> needsRenderAvatar, read when the avatar is drawn; the attachments' mouselook
    // visibility, LLVOAvatarSelf::updateAttachmentVisibility), set for this frame and given back after it
    static LLCachedControl<bool> hide_me(gSavedSettings, "WolfVRHideAvatar", false);
    const bool hiding = world && hide_me && isAgentAvatarValid();
    const bool shown_before = gAgent.getShowAvatar();
    if (hiding)
    {
        gAgent.setShowAvatar(false);
        gAgentAvatarp->updateAttachmentVisibility(CAMERA_MODE_MOUSELOOK);
    }
    // [VR RENDER SIZE] the world's area for this frame: the eye's own square while in VR 3D Mode
    static LLCachedControl<bool> eye_size(gSavedSettings, "WolfVREyeRenderSize", true);
    const LLRect real = gViewerWindow->getWorldViewRectRaw();
    // [VR EYE OFFSCREEN 2026-11-07] the picture's eye size (h: WolfVRStream::frameSize, the headset's quality step),
    // drawn offscreen, not capped by the window; WolfVREyeOffscreen off (or no target): the window-capped square
    static LLCachedControl<bool> eye_offscreen(gSavedSettings, "WolfVREyeOffscreen", true);
    // [VR TEXTURE BIAS 2026-11-07] the mip level the textures are sampled at, shifted (negative = sharper) while the
    // headset is drawn in 3D (WolfVRTextureLodBias, default 0 = none); back to 0 the frame VR 3D ends. Every image takes
    // the change at its next bind (LLImageGL::dirtyTexOptions; llrender.cpp apply_wolf_lod_bias). Clamped to the
    // range a resident could mean (-2 .. 0): a positive bias would only blur.
    {
        static LLCachedControl<F32> vr_bias(gSavedSettings, "WolfVRTextureLodBias", 0.f);
        const F32 want = world ? llclamp((F32)vr_bias(), -2.f, 0.f) : 0.f;
        if (want != gWolfLodBias)
        {
            gWolfLodBias = want;
            LLImageGL::dirtyTexOptions();
            LL_INFOS("WolfVR") << "VR texture LOD bias now " << want << LL_ENDL;
        }
    }
    const bool offscreen = world && eye_size && eye_offscreen && (S32)h / 8 * 8 >= 256 && eyeTargetFor((S32)h / 8 * 8);
    const S32 side = (offscreen ? (S32)h : llmin((S32)h, real.getHeight(), real.getWidth())) / 8 * 8;
    if (world && eye_size && side >= 256)
    {
        const LLRect over = offscreen ? LLRect(0, side, side, 0) : LLRect(real.mLeft, real.mBottom + side, real.mLeft + side, real.mBottom);
        if (!gEyeRect.active || over != gEyeRect.over || offscreen != gEyeRect.offscreen)
        {
            gResizeScreenTexture = true;   // the targets follow, once
            // [VR EYE OFFSCREEN] measured, once per change: what each eye is really drawn at
            LL_INFOS("WolfVR") << "VR eye: drawn at " << side << " px " << (offscreen ? "offscreen" : "in the window")
                               << " for a " << h << " px picture eye (window world view " << real.getWidth() << "x"
                               << real.getHeight() << ")" << LL_ENDL;
        }
        if (!offscreen && gEyeTarget.isComplete()) gEyeTarget.release();   // [VR EYE OFFSCREEN] switched off: not kept
        gEyeRect.active = true;
        gEyeRect.offscreen = offscreen;
        gEyeRect.real = real;
        gEyeRect.over = over;
        useEyeRect(true);
    }
    else if (gEyeRect.active)
    {
        gEyeRect.active = false;
        gEyeRect.offscreen = false;
        gResizeScreenTexture = true;   // back to the window's own size
        gEyeTarget.release();          // [VR EYE OFFSCREEN] not bound here (unbound after every pass below)
    }
    if (!stereo)
    {
        if (gPaused) gDisplaySwapBuffers = false;   // not shown; swap() sets it back
        bindEyeTarget();     // [VR EYE OFFSCREEN] (only while offscreen)
        display();
        unbindEyeTarget();   // [VR EYE OFFSCREEN] a pass that returned before captureWorld
        if (WolfVkNative::isActive() && gPaused) WolfVkNative::endUnshownFrame();
        gDisplaySwapBuffers = true;
        if (gParts.since > 0) gParts.eye0 += LLTimer::getTotalSeconds() - t0;   // [W114-VULKAN 2026-11-27] the desktop's one display()
        if (world && captureReady()) collectCapture();   // [VR READBACK POLL 2026-11-09] (see the stereo pass below)
    }
    else
    {
        gEye = 0;
        gDisplaySwapBuffers = false;
        bindEyeTarget();     // [VR EYE OFFSCREEN]
        display();
        unbindEyeTarget();
        // Submit the left eye's command buffer immediately so the GPU starts executing while the CPU records the
        // right eye, and so the right eye gets a fresh per-frame ring budget.
        if (WolfVkNative::isActive()) WolfVkNative::endUnshownFrame();
        // [VR READBACK WAIT 2026-11-09] the last picture, waited for here up to kReadbackWaitMs. Measured in the emulator
        // (os-vk1, Vulkan mode, 1360 px eyes): readback 44 ms of a 119 ms total, the graphics card finishing 20-21 ms after
        // the processor ("GPU done after the CPU by 20 ms") - so the picture was not done at any look before the next
        // right eye. When the card is behind like that the processor stops and waits for it later in this same frame
        // anyway (LLPipeline's sky composite reads the sky back: "wolfsky composite R 22 ms" in the same log), so
        // waiting for the picture here first costs the frame nothing and sends the picture about one frame sooner;
        // when the card keeps up (OpenGL mode there: 3 ms behind) the copy is done already and nothing waits.
        if (captureReady()) collectCapture(kReadbackWaitMs);
        t1 = LLTimer::getTotalSeconds();
        gStamp.eye0 = wolfvr::clockMs();   // [VR STAGES]
        gEye = 1;
        // set again (an early return in the left eye's display() skips swap()); paused: the right eye is not shown either
        gDisplaySwapBuffers = !gPaused;
        gDepthDirty = true;           // the depth buffer is the other eye's; do not trust it for occlusion
        bindEyeTarget();     // [VR EYE OFFSCREEN]
        display();
        unbindEyeTarget();
        if (WolfVkNative::isActive()) WolfVkNative::endUnshownFrame();
        gEye = -1;
        gDisplaySwapBuffers = true;
        // [VR READBACK POLL 2026-11-09] Paul (Quest 3): "When I turn my head to the left and right there's a tiny bit of
        // lag, where there is black". His stages (15:32-15:34Z): readback 38-47 ms of a 140-180 ms head-pose-to-shown,
        // about one whole frame (22-27 frames a second). The picture is read at the end of the right eye's world and was
        // looked for again only at the start of the next frame (pumpInput) and at the next right eye: when the graphics
        // card had not finished it by the next frame's start ("GPU done after the CPU by 18 ms" in his log), it waited a
        // whole frame. Looked for here too, after the right eye's UI and swap, and between the next frame's eyes (above;
        // about 20 ms after the read, past the card's 17-21 ms lag) - never waited for: the same copy, made sooner.
        if (captureReady()) collectCapture();
        if (gParts.since > 0)   // [VR FRAME PARTS] counting this frame
        {
            const F64 t2 = LLTimer::getTotalSeconds();
            gParts.eye0 += t1 - t0;
            gParts.eye1 += t2 - t1;
            partsGpuMark();
        }
    }
    useEyeRect(false);   // [VR RENDER SIZE] the real area for everything between frames (UI, picks, pointer)
    if (hiding && isAgentAvatarValid())
    {
        gAgent.setShowAvatar(shown_before);
        gAgentAvatarp->updateAttachmentVisibility(gAgentCamera.getCameraMode());
    }
    if (world) setPickCamera();   // the head centre again for the rest of the frame and the next idle loop
    const bool was_paused = gPaused;
    gPaused = false;
    if (!gDebugStats) return;   // [VR LEAN] no measuring unless asked for
    // Numbers every 10 s while the headset is in 3D Mode: the cost of the frame, for comparing mono and stereo.
    const F64 t2 = LLTimer::getTotalSeconds();
    if (!WolfVRStream::worldWanted()) { gTimes = FrameTimes(); return; }
    if (gTimes.n && gTimes.stereo != stereo) gTimes = FrameTimes();
    if (!gTimes.n) gTimes.since = t0;
    gTimes.stereo = stereo;
    gTimes.sum += t2 - t0;
    gTimes.eye0 += t1 - t0;
    gTimes.n++;
    if (t2 - gTimes.since >= 10.0)
    {
        const F64 span = t2 - gTimes.since;
        LL_INFOS("WolfVR") << "VR 3D " << (stereo ? "stereo" : "mono") << ": " << gTimes.n / span << " frames/s, display "
                           << gTimes.sum / gTimes.n * 1000.0 << " ms/frame"
                           << (stereo ? " (left eye " + llformat("%.2f", gTimes.eye0 / gTimes.n * 1000.0) + " ms)" : std::string())
                           << ", picture " << w << "x" << h << (was_paused ? ", desktop paused" : ", desktop drawn") << LL_ENDL;
        gTimes = FrameTimes();
    }
}

void captureFrame() { captureInto(false); }

// [W111 VIDEO 2026-11-24] see wolfvrscreen.h
U32 wholeWindowFramebuffer()
{
    if (!gViewerWindow || gGLManager.mIsNativeVulkan) return 0;
    if (!WolfVkBridge::isActive()) return 0;   // OpenGL mode: the back buffer is the whole window
    const S32 ww = gViewerWindow->getWindowWidthRaw(), wh = gViewerWindow->getWindowHeightRaw();
    if (ww <= 0 || wh <= 0) return 0;
    GLint read_fb = 0, draw_fb = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
    const GLboolean srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (srgb) glDisable(GL_FRAMEBUFFER_SRGB);   // composeVkBigScreen's precondition (captureInto does the same)
    if (scissor) glDisable(GL_SCISSOR_TEST);
    const U32 fbo = composeVkBigScreen(ww, wh);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
    if (read_fb == 0) glReadBuffer(GL_BACK);
    if (srgb) glEnable(GL_FRAMEBUFFER_SRGB);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    return fbo;
}

void keepWorldForBigScreen()
{
    // [VR BIG SCREEN VULKAN 2026-11-09] see VkBigScreen. Only what captureInto(false) would use this frame: Vulkan mode,
    // Big Screen streaming, a real frame (not a snapshot or reflection-probe pass)
    // [W111 VIDEO 2026-11-24] ...or the video recorder recording with the interface shown (WolfRecorder::wantsWholeWindow)
    if (gGLManager.mIsNativeVulkan || !WolfVkBridge::isActive() || gSnapshot || gCubeSnapshot || !gViewerWindow
        || !(WolfVRStream::bigScreenWanted() || WolfRecorder::wantsWholeWindow())) return;
    const S32 ww = gViewerWindow->getWindowWidthRaw(), wh = gViewerWindow->getWindowHeightRaw();
    if (!ensureVkBigTextures(ww, wh)) return;
    GLint read_fb = 0, draw_fb = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_fb);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_fb);
    const GLboolean srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (srgb) glDisable(GL_FRAMEBUFFER_SRGB);   // the pixels as they are, as WolfVkShare::glCaptureWorld copies them
    if (scissor) glDisable(GL_SCISSOR_TEST);
    // the same copy WolfVkShare::glCaptureWorld makes into the shared world layer (default framebuffer, GL_BACK, the
    // window's rectangle from 0,0), into GL's own texture
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gVkBig.world_fbo);
    glBlitFramebuffer(0, 0, ww, wh, 0, 0, ww, wh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read_fb);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw_fb);
    if (read_fb == 0) glReadBuffer(GL_BACK);
    if (srgb) glEnable(GL_FRAMEBUFFER_SRGB);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    gVkBig.kept = true;
    gVkBig.kept_frame = LLFrameTimer::getFrameCount();
}

void captureWorld()
{
    if (gSnapshot || gCubeSnapshot) return;   // a snapshot or reflection-probe pass is not the headset's view
    captureInto(true);
    gCrop.on = false;   // the headset's window is for the world only: the HUDs and the UI after it are drawn as always
    // [VR EYE OFFSCREEN 2026-11-07] the eye's target is finished with: the HUDs and UI after it go to the window as
    // always, and a pass that shows the desktop (uiSkipped false) puts the eye's picture in the window's world view
    // first, as the in-window square was before
    if (!gEyeBound) return;
    unbindEyeTarget();
    if (uiSkipped() || !gEyeTarget.isComplete()) return;
    const LLRect& r = gEyeRect.real;
    const S32 s = llmin(r.getWidth(), r.getHeight());
    if (s <= 0) return;
    if (gGLManager.mIsNativeVulkan)
    {
        WolfVkNative::vrBlitTargetToWindow(&gEyeTarget, r.mLeft, r.mBottom, r.mLeft + s, r.mBottom + s);
        return;
    }
    LLGLDisable scissor(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, gEyeTarget.getFBO());
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, (GLint)gEyeTarget.getWidth(), (GLint)gEyeTarget.getHeight(), r.mLeft, r.mBottom, r.mLeft + s,
                      r.mBottom + s, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
}

// [VR 3D 2026-11-03] Turn this frame's camera to the headset's pose: the avatar's heading (yaw only) plus the head's
// own rotation, so turning the avatar still turns the view and the head looks around in it.
// WebXR space is right-handed, +Y up, -Z forward (wolfvrpipe_video.h Quat); the viewer's is X forward (at), Y left,
// Z up (llcoordframe.h). A vector (x, y, z) in head space is therefore -z forward, -x left, +y up.
// [VR 3D FIX 2026-11-04] First person at the avatar's eyes (buildMap), and in stereo each eye's own off-axis frustum.
void applyHeadCamera()
{
    LLViewerCamera* cam = LLViewerCamera::getInstance();
    const bool want = !gSnapshot && !gCubeSnapshot && WolfVRStream::worldWanted();
    // [VR STEREO] the right eye uses the left eye's head pose, so the two halves of one picture always match
    wolfvr::HeadPose hp = gEye == 1 ? gFramePose : want ? WolfVRStream::headPose() : wolfvr::HeadPose();
    if (!want) hp.valid = false;
    gCrop.on = false;
    if (!hp.valid)
    {
        if (gCameraOverridden)
        {
            cam->setViewNoBroadcast(gSavedView);
            gCameraOverridden = false;
        }
        gFramePose = wolfvr::HeadPose();
        gMap.valid = false;
        gLean.set = false;
        gRig.set = false;   // out of VR: the next session takes the avatar's facing again
        gView = View();     // [VR CAMERA CONTROLS] and the default place
        return;
    }
    if (!gCameraOverridden)
    {
        gSavedView = cam->getView();
        gHudSince = LLTimer::getTotalSeconds();   // [VR NAME TAGS] this 3D session's start, for its one log line
        gHudLogged = false;
        gCameraOverridden = true;
    }
    if (gEye != 1)
    {
        buildMap(hp);   // once per frame: the right eye keeps the left eye's head
        if (hp.has_tan) widenEyeWindows(hp);   // [VR OVERSCAN 2026-11-09] (the right eye's gFramePose already is)
    }
    LLVector3 at = headToAgent(gMap, 0.f, 0.f, -1.f), lft = headToAgent(gMap, -1.f, 0.f, 0.f), u = headToAgent(gMap, 0.f, 1.f, 0.f);
    at.normVec(); lft.normVec(); u.normVec();
    cam->setAxes(at, lft, u);
    hp.stereo = gEye >= 0;
    if (gEye >= 0 && hp.has_tan)
    {
        // This eye's window [L, R] x [B, T] (tangents) fills the whole world view. The camera itself stays the smallest
        // symmetric one that contains it (vertical tangent V, horizontal V * aspect), so culling, LOD and picking see
        // everything the eye does; the projection is that one, scaled and shifted onto the window (eyeCrop, applied
        // in LLViewerCamera::setPerspective the way its own zoomed tiles are).
        const F32* w = hp.tan + 4 * gEye;
        const F32 A = llmax(0.1f, cam->getAspect());
        const F32 V = llmax(llmax(std::fabs(w[2]), std::fabs(w[3])), llmax(std::fabs(w[0]), std::fabs(w[1])) / A);
        cam->setViewNoBroadcast(2.f * std::atan(V));
        gCrop.on = true;
        gCrop.ax = 2.f * V * A / (w[1] - w[0]);
        gCrop.bx = -(w[1] + w[0]) / (w[1] - w[0]);
        gCrop.ay = 2.f * V / (w[3] - w[2]);
        gCrop.by = -(w[3] + w[2]) / (w[3] - w[2]);
        hp.fov_deg = 2.f * std::atan(V) * RAD_TO_DEG;
    }
    else if (gEye < 0 && hp.has_tan)
    {
        // [VR CENTRE 2026-11-04] one view for both eyes (WolfVRStereo off): drawn from the head's centre for the window
        // that covers both eyes' frusta; with its depth the headset makes each eye's view from it (vrdepth.js), at
        // half the PC's cost of two real eyes
        F32 w[4] = {llmin(hp.tan[0], hp.tan[4]), llmax(hp.tan[1], hp.tan[5]), llmin(hp.tan[2], hp.tan[6]), llmax(hp.tan[3], hp.tan[7])};
        const F32 A = llmax(0.1f, cam->getAspect());
        const F32 V = llmax(llmax(std::fabs(w[2]), std::fabs(w[3])), llmax(std::fabs(w[0]), std::fabs(w[1])) / A);
        cam->setViewNoBroadcast(2.f * std::atan(V));
        gCrop.on = true;
        gCrop.ax = 2.f * V * A / (w[1] - w[0]);
        gCrop.bx = -(w[1] + w[0]) / (w[1] - w[0]);
        gCrop.ay = 2.f * V / (w[3] - w[2]);
        gCrop.by = -(w[3] + w[2]) / (w[3] - w[2]);
        hp.fov_deg = 2.f * std::atan(V) * RAD_TO_DEG;
        std::memcpy(hp.tan, w, sizeof w);   // the header's first window is this one (the page reads it as the centre's)
    }
    else
    {
        // mono (or a page without the eye windows): the square picture is 100 degrees across both ways, or what the
        // headset measured covers both its eyes' frusta (wolfvr.js eyeFov); the viewer's FOV is vertical
        const F32 fov = hp.fov_deg > 0.f ? hp.fov_deg : 100.f;
        cam->setViewNoBroadcast(fov * DEG_TO_RAD);
        hp.fov_deg = fov;
        hp.has_tan = false;
    }
    if (gEye >= 0)
    {
        // [VR STEREO 2026-11-04] this eye's own position: the head centre plus the eye's offset in head space, turned
        // with the head. Axes stay parallel: WebXR gives both eyes the head's orientation on Quest.
        const F32* e = hp.eye + 3 * gEye;
        cam->setOrigin(gMap.base + headToAgent(gMap, e[0], e[1], e[2]));
    }
    else
    {
        cam->setOrigin(gMap.base);
    }
    gFramePose = hp;
    gMap.view = cam->getView();
}

void noteDepthRange(F32 znear, F32 zfar)
{
    gCrop.zn = znear;
    gCrop.zf = zfar;
}

bool eyeCrop(F32& ax, F32& bx, F32& ay, F32& by)
{
    // on from applyHeadCamera until the world for the headset is captured (captureWorld), never for the UI after it
    if (!gCrop.on) return false;
    ax = gCrop.ax; bx = gCrop.bx; ay = gCrop.ay; by = gCrop.by;
    return true;
}

bool pointerActive() { return gPointerUsed > 0 && LLTimer::getTotalSeconds() - gPointerUsed < 2.0; }

// [VR SIT 2026-11-04] Paul: "i couldnt sit on a plane because touching it bought up a menu". The trigger on an object is
// the desktop's left click - a touch, which on a plane's script brings up its own menu, as on the desktop. The bar's Sit
// sits on what the pointer was on in the last 8 seconds (the pie menu's Sit, B, still works as before).
bool aimedObject(LLUUID& id)
{
    if (gPtr.obj.isNull() || LLTimer::getTotalSeconds() - gPtr.obj_at > 8.0) return false;
    id = gPtr.obj;
    return true;
}

// [VR AUDIO 2026-11-04] The ears follow the head: audio_update_listener (llvieweraudio.cpp, idle, before display() turns
// the camera to the head) asks here for the newest head pose's axes, the same mapping as applyHeadCamera, so a sound
// stays where it is in the world when the head turns.
bool listenerAxes(LLVector3& at, LLVector3& up)
{
    if (gSnapshot || gCubeSnapshot || !WolfVRStream::worldWanted()) return false;
    const wolfvr::HeadPose hp = WolfVRStream::headPose();
    if (!hp.valid) return false;
    HeadMap m;
    m.fwd = gRig.set ? gRig.fwd : avatarHeading();   // the rig's heading: the ears turn with the view
    m.up = LLVector3::z_axis;
    m.left = m.up % m.fwd;
    std::memcpy(m.q, hp.q, sizeof m.q);
    at = headToAgent(m, 0.f, 0.f, -1.f);
    up = headToAgent(m, 0.f, 1.f, 0.f);
    at.normVec();
    up.normVec();
    return true;
}

namespace
{
// A point (agent coordinates) to the window pixel the viewer's pick turns back into a ray through it: the exact inverse
// of LLViewerWindow::mouseDirectionGlobal (UI-scaled coordinates: the vertical field of view across the world view's
// height, centred on it), then to raw pixels (LLViewerWindow::handleAnyMouseClick divides by the display scale).
bool projectToWindow(const LLVector3& p, LLCoordGL& out)
{
    const LLViewerCamera* cam = LLViewerCamera::getInstance();
    const LLVector3 v = p - cam->getOrigin();
    const F32 a = v * cam->getAtAxis();
    if (a < 0.05f) return false;
    const LLRect wr = gViewerWindow->getWorldViewRectScaled();
    const F32 dist = (F32)wr.getHeight() * 0.5f / std::tan(cam->getView() * 0.5f);
    const F32 xs = (F32)wr.getCenterX() - dist * (v * cam->getLeftAxis()) / a;
    const F32 ys = (F32)wr.getCenterY() + dist * (v * cam->getUpAxis()) / a;
    if (xs < wr.mLeft || xs > wr.mRight || ys < wr.mBottom || ys > wr.mTop) return false;
    const LLVector2 sc = gViewerWindow->getDisplayScale();
    out = LLCoordGL(ll_round(xs * sc.mV[VX]), ll_round(ys * sc.mV[VY]));
    return true;
}

LLCoordGL layerToWindow(F32 u, F32 v)
{
    const S32 ww = gViewerWindow->getWindowWidthRaw(), wh = gViewerWindow->getWindowHeightRaw();
    return LLCoordGL(llclamp((S32)(u * ww), 0, ww - 1), llclamp((S32)((1.f - v) * wh), 0, wh - 1));
}

const char* cursorName()
{
    switch (gViewerWindow->getWindow()->getCursor())
    {
    case UI_CURSOR_HAND: return "touch";
    case UI_CURSOR_TOOLSIT: return "sit";
    case UI_CURSOR_TOOLBUY: return "buy";
    case UI_CURSOR_TOOLPAY: return "pay";
    case UI_CURSOR_TOOLOPEN: return "open";
    case UI_CURSOR_TOOLPLAY: case UI_CURSOR_TOOLPAUSE: case UI_CURSOR_TOOLMEDIAOPEN: return "media";
    case UI_CURSOR_IBEAM: return "text";
    case UI_CURSOR_TOOLGRAB: case UI_CURSOR_GRABLOCKED: return "grab";
    default: return "";
    }
}

// Where the pointer is this frame: what it is on (a press keeps what it was pressed on until it is let go), the window
// pixel, and the distance along the ray for the headset's dot. Then the mouse is moved there and the page told.
void updatePointer(bool force)
{
    const F64 now = LLTimer::getTotalSeconds();
    const bool live = gPtr.heard > 0 && now - gPtr.heard < 0.5 && gMap.valid && WolfVRStream::worldWanted();
    const bool held = gPtr.held[0] != Aim::NONE || gPtr.held[2] != Aim::NONE;
    if (!live && !held && gPtr.aim == Aim::NONE && gPtr.idle) return;   // nothing to do until a ray comes (lean)
    if (!live && !held)
    {
        if (gPtr.aim != Aim::NONE) { gPtr.aim = Aim::NONE; gPtr.pos_ok = false; }
    }
    else
    {
        LLCoordGL layer_pos;
        const bool on_layer = gPtr.has_layer && (layer_pos = layerToWindow(gPtr.lu, gPtr.lv), layerHasPixel(layer_pos.mX, layer_pos.mY));
        Aim aim = held ? (gPtr.held[0] != Aim::NONE ? gPtr.held[0] : gPtr.held[2]) : on_layer ? Aim::UI : Aim::WORLD;
        LLCoordGL pos;
        bool ok = false;
        if (aim == Aim::UI)
        {
            pos = gPtr.has_layer ? layerToWindow(gPtr.lu, gPtr.lv) : gPtr.pos;
            ok = true;
            gPtr.dist = -1.f;
        }
        else
        {
            // the ray in the viewer's world: reference space -> the head as last drawn (gMap) -> agent coordinates
            const F32 ro[3] = {gPtr.o[0] - (gMap.has_p ? gMap.p[0] : 0.f), gPtr.o[1] - (gMap.has_p ? gMap.p[1] : 0.f),
                               gPtr.o[2] - (gMap.has_p ? gMap.p[2] : 0.f)};
            const LLVector3 O = gMap.base + refToAgent(gMap, ro[0], ro[1], ro[2]);
            LLVector3 D = refToAgent(gMap, gPtr.d[0], gPtr.d[1], gPtr.d[2]);
            D.normVec();
            if (force || now - gPtr.cast_at >= 1.0 / 30.0)   // the ray test at most 30 times a second
            {
                gPtr.cast_at = now;
                LLVector4a start, end, hit;
                start.load3(O.mV);
                end.load3((O + D * kReach).mV);
                S32 face = -1;
                LLViewerObject* obj = gPipeline.lineSegmentIntersectInWorld(start, end, false, false, true, false, &face,
                                                                            nullptr, nullptr, &hit, nullptr, nullptr, nullptr);
                if (obj)
                {
                    LLVector3 h(hit.getF32ptr());
                    gPtr.dist = (h - O).length();
                    gPtr.prim = obj->getPCode() == LL_PCODE_VOLUME;
                    // [VR SIT 2026-11-04] the object the pointer is on, for the bar's Sit (WolfVRScreen::aimedObject)
                    if (gPtr.prim) { LLViewerObject* root = obj->getRootEdit(); gPtr.obj = (root ? root : obj)->getID(); gPtr.obj_at = now; }
                }
                else
                {
                    gPtr.dist = -1.f;
                    gPtr.prim = false;
                }
            }
            const LLVector3 target = O + D * (gPtr.dist > 0.f ? gPtr.dist : kReach);
            if (gDebugStats) { gPtr.dbg_dir = target - LLViewerCamera::getInstance()->getOrigin(); gPtr.dbg_dir.normVec(); }
            ok = projectToWindow(target, pos);
            if (!ok && held) { pos = gPtr.pos; ok = gPtr.pos_ok; }
        }
        if (!ok) aim = Aim::NONE;
        if (ok && (!gPtr.pos_ok || pos.mX != gPtr.pos.mX || pos.mY != gPtr.pos.mY || aim != gPtr.aim))
        {
            gViewerWindow->handleMouseMove(gViewerWindow->getWindow(), pos, MASK_NONE);
        }
        gPtr.aim = aim;
        gPtr.pos = pos;
        gPtr.pos_ok = ok;
    }
    // tell the page where the ray landed and what the viewer would do there (its cursor), when it changes
    const char* kind = gPtr.aim == Aim::UI ? "ui" : gPtr.aim == Aim::WORLD ? "world" : "none";
    const char* cur = gPtr.aim == Aim::NONE ? "" : cursorName();
    const std::string msg = llformat("{\"t\":\"aim\",\"k\":\"%s\",\"d\":%.2f,\"c\":\"%s\",\"o\":%d}", kind,
                                     gPtr.aim == Aim::WORLD ? gPtr.dist : -1.f, cur, gPtr.aim == Aim::WORLD && gPtr.prim ? 1 : 0);
    if (msg != gPtr.sent && (force || now - gPtr.sent_at >= 1.0 / 30.0))
    {
        gPtr.sent = msg;
        gPtr.sent_at = now;
        WolfVRStream::sendText(msg);
    }
    gPtr.idle = gPtr.aim == Aim::NONE && msg == gPtr.sent;
}

// A press or release of the 3D pointer: on what the ray is on now (a press), or on what the press was on (a release).
void pointerButton(const wolfvr::InputEvent& e)
{
    const int bi = e.button == 2 ? 2 : 0;
    LLWindow* window = gViewerWindow->getWindow();
    if (e.type == wolfvr::InputEvent::Type::DOWN)
    {
        if (gPtr.held[bi] != Aim::NONE) return;
        updatePointer(true);
        if (gPtr.aim == Aim::NONE || !gPtr.pos_ok) return;
        gPtr.held[bi] = gPtr.aim;
        const bool dbg_mouse = LLView::sDebugMouseHandling;
        if (gDebugStats) LLView::sDebugMouseHandling = true;   // [VR LEAN] debug only: the viewer logs who took the press
        const bool handled = bi == 2 ? gViewerWindow->handleRightMouseDown(window, gPtr.pos, MASK_NONE)
                                     : gViewerWindow->handleMouseDown(window, gPtr.pos, MASK_NONE);
        LLView::sDebugMouseHandling = dbg_mouse;
        if (gDebugStats)
        {
            // [VR LEAN] debug only: what one press did (one line per press, never per frame)
            const LLPickInfo& pk = LLToolPie::getInstance()->getPick();
            LL_INFOS("WolfVR") << "pointer " << (bi == 2 ? "right" : "left") << " down on " << (gPtr.aim == Aim::UI ? "UI" : "world")
                               << " at " << gPtr.pos.mX << "," << gPtr.pos.mY << " (" << gPtr.dist << " m), handled " << handled
                               << ", tool " << LLToolMgr::getInstance()->getCurrentTool()->getName() << ", last pick type "
                               << (S32)pk.mPickType << " object " << (pk.getObject() ? pk.getObject()->getID().asString() : std::string("none"))
                               << ", camera at " << LLViewerCamera::getInstance()->getOrigin() << " view " << LLViewerCamera::getInstance()->getView()
                               << ", ray through the pixel " << gViewerWindow->mouseDirectionGlobal(ll_round(gPtr.pos.mX / gViewerWindow->getDisplayScale().mV[VX]),
                                                                                                   ll_round(gPtr.pos.mY / gViewerWindow->getDisplayScale().mV[VY]))
                               << " towards the hit " << gPtr.dbg_dir << " display scale " << gViewerWindow->getDisplayScale()
                               << ", mouse captor " << (gFocusMgr.getMouseCapture() ? gFocusMgr.getMouseCapture()->getName() : std::string("none"))
                               << LL_ENDL;
        }
    }
    else
    {
        if (gPtr.held[bi] == Aim::NONE) return;
        updatePointer(true);
        gPtr.held[bi] = Aim::NONE;
        if (bi == 2) gViewerWindow->handleRightMouseUp(window, gPtr.pos, MASK_NONE);
        else gViewerWindow->handleMouseUp(window, gPtr.pos, MASK_NONE);
    }
}
}

// [VR KEYBOARD 2026-11-05] Paul: "the user can still use the keyboard while in vr, i find using cursors way easier than
// using the controllers" - the PC keyboard did not move him in VR, which the test rig could not reproduce with real key
// presses (scripts/wolfvr/e2e_keyboard.mjs). While a headset is in VR, one line every 30 s says what the PC keyboard
// did: how many presses of the moving keys the viewer received (LLKeyboard's key levels, which SDL's key events set:
// llwindowsdl2.cpp gatherInput -> LLKeyboardSDL::handleKeyDown), in how many frames one was held, in how many frames
// the window did not have the desktop's keyboard (LLFocusMgr::getAppHasFocus, cleared by
// LLViewerWindow::handleFocusLost), and what in the viewer has the keyboard now (it gets the keys before the avatar:
// LLViewerWindow::handleKey). So a session where the keys do nothing shows whether they reached the viewer at all.
void pcKeyboardSummary()
{
    // the walking, turning and flying keys (key_bindings.xml third_person: arrows, Page Up / Down, W A S D, E C)
    static const KEY kMoveKeys[] = { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_PAGE_UP, KEY_PAGE_DOWN,
                                     'W', 'A', 'S', 'D', 'E', 'C' };
    constexpr size_t kN = sizeof(kMoveKeys) / sizeof(kMoveKeys[0]);
    static bool s_prev[kN] = {};
    static U32 s_presses = 0, s_held = 0, s_frames = 0, s_away = 0;
    static F64 s_since = 0.0;
    if (!gKeyboard || !WolfVRStream::headsetInVR())
    {
        s_since = 0.0;   // counted afresh the next time a headset is in VR
        return;
    }
    const F64 now = LLTimer::getTotalSeconds();
    if (s_since == 0.0)
    {
        s_since = now;
        s_presses = s_held = s_frames = s_away = 0;
        for (bool& p : s_prev) p = false;
    }
    ++s_frames;
    if (!gFocusMgr.getAppHasFocus()) ++s_away;
    bool any = false;
    for (size_t i = 0; i < kN; ++i)
    {
        const bool down = gKeyboard->getKeyDown(kMoveKeys[i]);
        if (down && !s_prev[i]) ++s_presses;
        s_prev[i] = down;
        any = any || down;
    }
    if (any) ++s_held;
    if (now - s_since < 30.0) return;
    const LLView* v = dynamic_cast<const LLView*>(gFocusMgr.getKeyboardFocus());
    LL_INFOS("WolfVR") << "PC keyboard in VR, last " << ll_round((F32)(now - s_since)) << " s: " << s_presses
                       << " presses of the moving keys, held in " << s_held << " of " << s_frames << " frames; the window "
                       << "had no keyboard in " << s_away << " frames; keyboard focus "
                       << (v ? v->getPathname() : std::string(gFocusMgr.getKeyboardFocus() ? "(not a view)" : "nobody")) << LL_ENDL;
    s_since = now;
    s_presses = s_held = s_frames = s_away = 0;
}

namespace
{
// [VR CAMERA ON ENTRY 2026-11-13] Paul (11-12): he had put the camera somewhere odd (Camera Controls, Alt-zoom, free
// camera), went into VR 3D Mode and was stuck getting the camera back. The headset's own view is placed from the
// avatar alone (buildMap: behind and above its eyes, or at its eyes with Hide my avatar) and starts afresh each time
// (applyHeadCamera resets gView and the rig while not in 3D Mode), but the DESKTOP camera's state was carried in, and
// that state decides what the headset's pointer and sticks do: in mouselook the pointer drives the mouselook tool
// (LLToolCompGun, lltoolmgr.cpp:128), which turns the avatar with the mouse, and the avatar is not drawn
// (LLAgent::needsRenderAvatar, llagent.cpp:2634); with the Camera Controls window's free camera (activate_camera_tool:
// LLToolCamera) every click on the world orbits the desktop camera instead of touching or sitting; a flycam (joystick)
// keeps the camera off the avatar; an Alt-zoom keeps the focus on an object. So on the way into 3D Mode the desktop
// camera gets the CAMERA steps of the viewer's own Reset View - the Escape key (menu_viewer.xml "Reset View",
// shortcut="Esc", View.ResetView -> llviewermenu.cpp:6058 handle_reset_view -> reset_view_final -> LLAgentCamera::
// resetView(true, true), llagentcamera.cpp:316) - and only those (Paul 2026-11-13, "camera only"): mouselook and the
// flycam left, the focus back on the avatar (Alt-zoom), the free camera off in every camera window, pan, orbit, roll
// and zoom cleared, the default (third-person, or a script's follow) camera. NOT the rest of Reset View: it would stop
// a walk-to (stopAutoPilot), close the Build window and its tools (hideInstance("build"), gBasicToolset), leave
// appearance editing (showPanel "my_outfits", and changeCameraToDefault leaves the customise camera), hide menus and
// unhighlight or deselect. Once, on entry only, so the camera controls still move the view afterwards (cameraKeys),
// and leaving 3D Mode finds a normal desktop camera (LLAgentCamera::updateCamera places it from that state every
// frame; applyHeadCamera gives back only the field of view, which updateCamera sets again too, llagentcamera.cpp:1636).
// A seat's own camera (the sit's CameraEyeOffset / CameraAtOffset, llviewermessage.cpp:5608 -> LLAgentCamera::
// setSitCamera, mSitCameraEnabled) is kept, as Reset View keeps it: resetView never clears it, only standing up
// (llvoavatar.cpp:9118) or the seat going (llagentcamera.cpp:1348) does - so the desktop shows the seat's camera after VR.
// The headset itself does not use it (buildMap anchors the head to the avatar's eyes on a seat too: a scripted camera
// metres away, moving with a vehicle, would be the uncommanded motion the nausea rule there forbids).
// gap: seconds since 3D Mode last ended (-1: the first time this run); pending: the entry was waiting for the log-in
void resetCameraForVR(F64 gap, bool pending)
{
    LLViewerJoystick* joy = LLViewerJoystick::getInstance();
    LLToolMgr* tools = LLToolMgr::getInstance();
    const bool flycam = joy->getOverrideCamera();
    const S32 mode_before = (S32)gAgentCamera.getCameraMode();
    const bool focus_before = gAgentCamera.getFocusOnAvatar();
    const F32 dist_before = (F32)(gAgentCamera.getCameraPositionGlobal() - gAgent.getPositionGlobal()).magVec();
    const bool free_before = LLFloaterCamera::inFreeCameraMode();
    const bool building = tools->inBuildMode();
    const F32 zoom_before = gAgentCamera.getCurrentCameraZoomFraction();
    if (gAgentCamera.cameraCustomizeAvatar())
    {
        // appearance editing owns the camera (LLAgentCamera::changeCameraToCustomizeAvatar); leaving it is not a
        // camera step (Reset View saves the wearable and opens My Outfits for it, llviewermenu.cpp:6060-6064). The
        // headset's head is placed from the avatar whatever the desktop camera does (buildMap).
        LL_INFOS("WolfVR") << "VR 3D: entering 3D Mode while editing appearance - the desktop camera is left to it ("
                           << (gap < 0.0 ? std::string("first entry") : llformat("%.1f s since the last exit", gap)) << ")" << LL_ENDL;
        gViewLog = "entering VR 3D Mode";
        return;
    }
    // Source: llviewermenu.cpp:6066-6073 handle_reset_view() - unless ResetViewTurnsAvatar, the focus goes back on the
    // avatar WITHOUT turning it (reset_axes false), so resetView's own setFocusOnAvatar below changes nothing more
    if (!gSavedSettings.getBOOL("ResetViewTurnsAvatar")) gAgentCamera.setFocusOnAvatar(true, false, false);
    // Source: llagentcamera.cpp:353, :381 resetView() - with FreezeTime on, the camera mode and position are left
    if (!gSavedSettings.getBOOL("FreezeTime"))
    {
        // Source: llagentcamera.cpp:355-360 resetView() - changeCameraToDefault, and the flycam toggled off. Here the
        // flycam goes first: changeCameraToDefault returns at once while it is on (llagentcamera.cpp:2590)
        if (flycam) handle_toggle_flycam();
        // Source: llagentcamera.cpp:2588 changeCameraToDefault() -> changeCameraToFollow / changeCameraToThirdPerson:
        // out of mouselook, the zoom back to INITIAL_ZOOM_FRACTION (:2680). Not only the camera: changeCameraToThirdPerson
        // also takes the pitch out of the AVATAR's at-axis when it is not seated (:2719-2726, gAgent.resetAxes) - the
        // stock side effect of Escape, kept (a pitched avatar is the mouselook look-down the reset is leaving).
        // Both switch to gBasicToolset when the mode changes (:2638-2641, :2700-2703), which ends the build tools, so
        // while building (LLToolMgr::inBuildMode, never true in mouselook, lltoolmgr.cpp:400) only the zoom is reset
        // here; the focus, pan and orbit below still bring the camera back behind the avatar.
        // UI: with HideUIControls on, changeCameraToDefault hides the UI as Escape does (:2603-2607, the resident's
        // own setting); leaving mouselook gives back the toolbars' own visibility (LLAgent::endAnimationUpdateUI:
        // setToolBarsVisible), which is not the whole-view gToolBarView->setVisible that WolfVRStream reconcileDesktop
        // uses to hide them in 3D Mode, so they stay hidden in the headset's 3D Mode.
        if (!building) gAgentCamera.changeCameraToDefault();
        else gAgentCamera.resetCameraZoomFraction();   // Source: llagentcamera.cpp:3324 (= :2680)
        // Source: llagentcamera.cpp:383-397 resetView() reset_camera - leaving mouse-steer, the focus on the avatar,
        // the roll cleared (mCameraFOVZoomFactor is set again from the focus every frame, llagentcamera.cpp:1507, and
        // setFocusOnAvatar clears it when the focus comes back, :3128)
        if (!gViewerWindow->getLeftMouseDown() && gAgentCamera.cameraThirdPerson())
        {
            LLVector3 agent_at_axis = gAgent.getAtAxis();
            agent_at_axis -= projected_vec(agent_at_axis, gAgent.getReferenceUpVector());
            agent_at_axis.normalize();
            gAgent.resetAxes(lerp(gAgent.getAtAxis(), agent_at_axis, LLSmoothInterpolation::getInterpolant(0.3f)));
        }
        gAgentCamera.setFocusOnAvatar(true, ANIMATE);
        gAgentCamera.resetCameraRoll();
    }
    // Source: llagentcamera.cpp:399-400 resetView() - the pan and orbit cleared
    gAgentCamera.resetPanDiff();
    gAgentCamera.resetOrbitDiff();
    // Source: llviewermenu.cpp:6077 handle_reset_view() - the camera windows out of free camera (and its LLToolCamera,
    // a transient tool only: clear_camera_tool, llfloatercamera.cpp:725, leaves the build tools as they are)
    LLFloaterCamera::resetCameraMode();
    // Source: llviewerjoystick.cpp:1419-1422 toggleFlycam() - leaving the flycam keeps its view "until the avatar moves"
    // (setCameraNeedsUpdate(false), read by LLViewerCamera::updateCameraLocation, llviewercamera.cpp:95); here the camera
    // must really come back, as llagentcamera.cpp:3436-3442 loadCameraPosition() does after the same handle_toggle_flycam
    if (flycam && !joy->getOverrideCamera()) joy->setCameraNeedsUpdate(true);
    LL_INFOS("WolfVR") << "VR 3D: camera reset on entering 3D Mode (camera only): desktop camera mode " << mode_before
                       << " -> " << (S32)gAgentCamera.getCameraMode() << ", focus on the avatar " << focus_before << " -> "
                       << gAgentCamera.getFocusOnAvatar() << ", flycam " << flycam << " -> " << joy->getOverrideCamera()
                       << ", free camera " << free_before << " -> " << LLFloaterCamera::inFreeCameraMode() << ", camera "
                       << dist_before << " m from the avatar before, zoom " << zoom_before << " -> "
                       << gAgentCamera.getCurrentCameraZoomFraction() << ", build tools " << building << " -> "
                       << tools->inBuildMode() << (building ? " (building: zoom reset, camera mode kept)" : "") << "; "
                       << (gap < 0.0 ? std::string("first entry") : llformat("%.1f s since the last exit", gap))
                       << (pending ? ", after waiting for the log-in and the avatar" : "") << LL_ENDL;
    gViewLog = "entering VR 3D Mode";   // where the head is placed, against the avatar's eyes, once it is (buildMap)
}
}

void pumpInput()
{
    WolfVRStream::pumpModeRequest();
    // [VR EXIT 2026-11-05] when the viewer starts / stops drawing two eyes (WolfVRStream::worldWanted: world mode and the
    // headset in VR) - with "the headset says it left VR" (wolfvrpipe.cpp) this shows whether an Exit VR was picked up
    {
        static bool s_world = false;
        // [VR CAMERA ON ENTRY] when 3D Mode last ended (-1: not yet). worldWanted needs a head pose in the last second
        // (Service::immersive, wolfvrpipe.cpp:2130), so a moment's Wi-Fi gap ends and restarts it; a return within the
        // same 2 s of grace the desktop gets (wolfvrstream.cpp:318 reconcileDesktop) is not a new entry and does not
        // reset the camera again (a moment's gap is not the resident coming into 3D Mode).
        static F64 s_world_ended = -1.0;
        // [VR CAMERA ON ENTRY] an entry before the viewer could reset (log-in not finished, disconnected, no avatar yet:
        // a headset already in 3D Mode at log-in) waits here and runs the first frame it can while in 3D Mode
        static bool s_pending = false;
        static F64 s_pending_gap = -1.0;
        const auto can_reset = []() { return LLStartUp::getStartupState() == STATE_STARTED && !gDisconnected && isAgentAvatarValid(); };
        const bool world = WolfVRStream::worldWanted();
        if (world != s_world)
        {
            s_world = world;
            // [VR CAMERA ON EXIT] why it ended, as far as can be told here: switched to Big Screen (still in VR), the
            // headset gone (no longer sent pictures), or the headset out of VR or its view paused - worldWanted needs a
            // head pose in the last second (Service::immersive, wolfvrpipe.cpp:2130), which a resident leaving VR and a
            // moment's Wi-Fi gap both stop, so those two are not told apart (the gap is the grace on the way back in)
            const char* why = world ? "" : WolfVRStream::bigScreenWanted() ? " (switched to Big Screen)"
                                         : !WolfVRStream::headsetActive() ? " (the headset is gone)"
                                         : " (the headset left VR, or its view paused: no head pose for a second)";
            LL_INFOS("WolfVR") << (world ? "VR 3D: drawing both eyes for the headset"
                                         : "VR 3D: stopped drawing the eyes, the desktop is itself again") << why << LL_ENDL;
            const F64 now = LLTimer::getTotalSeconds();
            if (!world)
            {
                s_world_ended = now;   // a reset still pending is kept: a return inside the grace still owes it
                // [VR CAMERA ON EXIT] the desktop camera's focus back on the avatar if the headset's camera controls
                // unlocked it (gViewMovedThisSession); as Reset View does it (llviewermenu.cpp:6072, no turn of the avatar),
                // with the pan and orbit the same presses may have left (llagentcamera.cpp:399-400)
                // (not while building: the Build window's own camera - EditCameraMovement - is the resident's choice)
                if (gViewMovedThisSession && LLStartUp::getStartupState() == STATE_STARTED && isAgentAvatarValid() &&
                    !gAgentCamera.cameraCustomizeAvatar() && !LLToolMgr::getInstance()->inBuildMode() &&
                    !gAgentCamera.getFocusOnAvatar())
                {
                    gAgentCamera.setFocusOnAvatar(true, false, false);
                    gAgentCamera.resetPanDiff();
                    gAgentCamera.resetOrbitDiff();
                    LL_INFOS("WolfVR") << "VR 3D: the camera controls used in the headset had unlocked the desktop camera; "
                                          "its focus is back on the avatar" << why << LL_ENDL;
                }
                gViewMovedThisSession = false;
                // [VR CAMERA ON ENTRY] the state the desktop camera goes back to, so a "my camera is still odd after VR"
                // report can be read from the log (only getters: calcCameraPositionTargetGlobal would step its lerps)
                if (LLStartUp::getStartupState() == STATE_STARTED)
                    LL_INFOS("WolfVR") << "VR 3D: desktop camera back in mode " << (S32)gAgentCamera.getCameraMode()
                                       << ", focus on the avatar " << gAgentCamera.getFocusOnAvatar() << ", flycam "
                                       << LLViewerJoystick::getInstance()->getOverrideCamera() << LL_ENDL;
            }
            else
            {
                // [VR CAMERA ON EXIT] a session's camera-controls use counts from its own entry: the exit branch clears it
                // too, but whatever a session cut short (logging out, disconnected) left behind is not carried in
                gViewMovedThisSession = false;
                const F64 gap = s_world_ended < 0.0 ? -1.0 : now - s_world_ended;
                if (gap >= 0.0 && gap < 2.0)
                    LL_INFOS("WolfVR") << llformat("VR 3D: back in 3D Mode after %.1f s - inside the 2 s grace, not a new "
                                                   "entry: the camera is left as it is", gap) << LL_ENDL;
                else if (can_reset())
                {
                    s_pending = false;
                    resetCameraForVR(gap, false);
                }
                else
                {
                    s_pending = true;
                    s_pending_gap = gap;
                    LL_INFOS("WolfVR") << "VR 3D: entered 3D Mode before the log-in or the avatar was ready - the camera "
                                          "reset waits for them" << LL_ENDL;
                }
            }
        }
        else if (world && s_pending && can_reset())
        {
            s_pending = false;
            resetCameraForVR(s_pending_gap, true);
        }
    }
    if (!gViewerWindow) return;
    pcKeyboardSummary();
    // [VR KEYBOARD 2026-11-05] Paul: "i had not selected the viewer and so when i'm using the keyboard its working with
    // another application". When a headset goes into VR (3D or Big Screen) and this window does not have the PC's
    // keyboard (LLFocusMgr::getAppHasFocus, set by the window's focus events: LLViewerWindow::handleFocus /
    // handleFocusLost), ask the desktop once to give it the keyboard. The desktop decides (llwindow.h
    // requestKeyboardFocus); the headset says so for as long as the keys go elsewhere (wolfvrui.cpp "pckeys").
    {
        static bool s_in_vr = false;
        const bool in_vr = WolfVRStream::headsetInVR();
        if (in_vr && !s_in_vr && !gFocusMgr.getAppHasFocus()) gViewerWindow->getWindow()->requestKeyboardFocus();
        s_in_vr = in_vr;
    }
    // [VR KEYBOARD 2026-11-05] debug only (WolfVRDebugStats): what has the PC keyboard, one line each time it changes
    // (the PC's keys go to the keyboard focus first: LLViewerWindow::handleKey)
    if (gDebugStats)
    {
        static const LLFocusableElement* s_kf = nullptr;
        LLFocusableElement* kf = gFocusMgr.getKeyboardFocus();
        if (kf != s_kf)
        {
            s_kf = kf;
            const LLView* v = dynamic_cast<const LLView*>(kf);
            LL_INFOS("WolfVR") << "keyboard focus now " << (v ? v->getPathname() : std::string(kf ? "(not a view)" : "nobody"))
                               << LL_ENDL;
        }
    }
    if (captureReady()) collectCapture();   // [VR READBACK 2026-11-04] last frame's picture, as soon as its copy is done
    const std::vector<wolfvr::InputEvent> events = WolfVRStream::takeInput();
    applyEvents(events);
    updatePointer(false);   // [VR WORLD POINTER] every frame while the ray is heard (and to let go when it is not)
    // the held stick, every frame
    const F64 now = LLTimer::getTotalSeconds();
    if (now - gStick.heard > 1.0) { gStick.x = gStick.y = 0.f; gStick.lift = 0; }
    const bool moving = std::fabs(gStick.x) > kDead || std::fabs(gStick.y) > kDead;
    if (!gAgent.isMovementLocked() && isAgentAvatarValid())
    {
        // stick y is negative pushed forward (xr-standard); moveLeft(+1) = left, stick x is positive to the right
        if (gStick.y < -kDead) gAgent.moveAt(1);
        else if (gStick.y > kDead) gAgent.moveAt(-1);
        // [VR VEHICLE 2026-11-04] Paul: "joysticks should control the vehicle if i am sat on one - i.e. emulate the
        // cursor keys". Seated on an object the stick's sideways push is the cursor keys' left and right: a turn
        // (llviewerinput.cpp agent_turn_left/right -> LLAgent::moveYaw, + = left, the YAW control flags a vehicle's
        // script takes with CONTROL_ROT_LEFT / CONTROL_ROT_RIGHT), not the strafe of Shift and the arrows. On foot it
        // stays a sidestep, with the right stick's comfort turn for turning.
        const bool vehicle = onVehicle();
        if (gStick.x < -kDead) { if (vehicle) gAgent.moveYaw(1.f); else gAgent.moveLeft(1); }
        else if (gStick.x > kDead) { if (vehicle) gAgent.moveYaw(-1.f); else gAgent.moveLeft(-1); }
        if (gStick.lift) gAgent.moveUp(gStick.lift);
    }
    const bool run = moving && llmax(std::fabs(gStick.x), std::fabs(gStick.y)) > kRun;
    if (run && !gStick.ran) { gAgent.setTempRun(); gStick.ran = true; }
    else if (!run && gStick.ran) { gAgent.clearTempRun(); gStick.ran = false; }
}

void applyEvents(const std::vector<wolfvr::InputEvent>& events)
{
    if (events.empty()) return;
    LLWindow* window = gViewerWindow->getWindow();
    using T = wolfvr::InputEvent::Type;
    for (const wolfvr::InputEvent& e : events)
    {
        const MASK mask = maskOf(e.mods);
        if (e.type == T::MOVE || e.type == T::DOWN || e.type == T::UP || e.type == T::WHEEL || e.type == T::RAY)
            gPointerUsed = LLTimer::getTotalSeconds();
        if (e.type == T::RAY)
        {
            std::memcpy(gPtr.o, e.o, sizeof gPtr.o);
            std::memcpy(gPtr.d, e.d, sizeof gPtr.d);
            gPtr.has_layer = e.has_layer;
            gPtr.lu = e.u;
            gPtr.lv = e.v;
            gPtr.heard = LLTimer::getTotalSeconds();
            continue;
        }
        if (e.world && (e.type == T::DOWN || e.type == T::UP))
        {
            pointerButton(e);   // [VR WORLD POINTER]
            continue;
        }
        // [VR HUD LAYER] a point on the UI layer is a point on the whole window (no letterbox)
        auto where = [&](const wolfvr::InputEvent& ev) {
            if (!ev.layer) return toWindow(ev.u, ev.v);
            const S32 ww = gViewerWindow->getWindowWidthRaw(), wh = gViewerWindow->getWindowHeightRaw();
            return LLCoordGL(llclamp((S32)(ev.u * ww), 0, ww - 1), llclamp((S32)((1.f - ev.v) * wh), 0, wh - 1));
        };
        switch (e.type)
        {
        case T::MOVE:
            gViewerWindow->handleMouseMove(window, where(e), mask);
            break;
        case T::DOWN:
        case T::UP:
        {
            const LLCoordGL pos = where(e);
            // [VR HUD LAYER] a press where the layer shows nothing would land on the world behind the desktop's view,
            // not on anything the resident can see in the headset: ignore it (and its release)
            const int bi = e.button == 2 ? 2 : 0;
            if (e.layer && e.type == T::DOWN && !layerHasPixel(pos.mX, pos.mY)) { gLayerDownIgnored[bi] = true; break; }
            if (e.type == T::UP && gLayerDownIgnored[bi]) { gLayerDownIgnored[bi] = false; break; }
            gViewerWindow->handleMouseMove(window, pos, mask);
            if (e.button == 2)
            {
                if (e.type == T::DOWN) gViewerWindow->handleRightMouseDown(window, pos, mask);
                else gViewerWindow->handleRightMouseUp(window, pos, mask);
            }
            else
            {
                if (e.type == T::DOWN) gViewerWindow->handleMouseDown(window, pos, mask);
                else gViewerWindow->handleMouseUp(window, pos, mask);
            }
            break;
        }
        case T::WHEEL:
            gViewerWindow->handleMouseMove(window, where(e), mask);
            gViewerWindow->handleScrollWheel(window, e.wheel);
            break;
        case T::KEY_DOWN:
        case T::KEY_UP:
        {
            if (!gKeyboard) break;
            KEY key = domKey(e.key);
            if (key == KEY_NONE && e.key.size() == 1 && (mask & (MASK_CONTROL | MASK_ALT)))
            {
                // a shortcut such as Ctrl+F: the viewer's key codes for letters and digits are upper-case ASCII
                const char c = e.key[0];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
                {
                    key = (KEY)((c >= 'a' && c <= 'z') ? c - 'a' + 'A' : c);
                }
            }
            if (key == KEY_NONE)
            {
                // A printable character without Ctrl/Alt is typed text: the page also sends it as "text".
                break;
            }
            if (e.type == T::KEY_DOWN) gKeyboard->handleTranslatedKeyDown(key, mask);
            else gKeyboard->handleTranslatedKeyUp(key, mask);
            // [VR KEYBOARD ENTER 2026-11-04] Paul: "i put test in the box with the keyboard and clicked enter but it did not
            // submit it". The viewer acts on Return only when it arrives as the CHARACTER 13 (LLViewerWindow::handleKey lets
            // a key under 0x80 "fall through to character handler first"; handleUnicodeChar: "We delay processing of
            // return keys until they arrive as a Unicode char"), which the window system sends with the key on the
            // desktop. The headset's Enter is a key only, so its character is given here, as the desktop's would be.
            if (e.type == T::KEY_DOWN && key == KEY_RETURN) gViewerWindow->handleUnicodeChar(13, mask);
            break;
        }
        case T::STICK:
            gStick.x = e.x;
            gStick.y = e.y;
            gStick.heard = LLTimer::getTotalSeconds();
            break;
        case T::LIFT:
            gStick.lift = e.wheel;
            gStick.heard = LLTimer::getTotalSeconds();
            break;
        case T::TURN:
            // One snap turn of 45 degrees (WolfStorm render_manager.js _updateVRInput, Meta's comfort default);
            // LLAgent::yaw turns the body about the up vector, + = left.
            if (!gAgent.isMovementLocked())
            {
                const F32 a = (F32)e.wheel * 45.f * DEG_TO_RAD;
                if (onVehicle())
                {
                    gRig.vehOff += a;   // [VR VEHICLE] a look to the side of the vehicle's heading (buildMap applies it)
                }
                else
                {
                    gAgent.yaw(a);
                    // [VR VIEW] the rig turns with it, by the same step (the only thing that turns the rig on foot)
                    gRig.fwd.rotVec(a, LLVector3::z_axis);
                    gRig.fwd.mV[VZ] = 0.f;
                    gRig.fwd.normVec();
                }
            }
            break;
        case T::ACTION:
            WolfVRUi::run(e.key, e.text);   // [VR CONTROLS 2026-11-04] an action-bar button (wolfvrui.cpp)
            break;
        case T::RAY:
            break;   // handled above
        case T::TELEPORT:
        {
            // [VR TELEPORT 2026-11-04] Paul: "i need to press trigger twice and tp to the place i've pressed". The
            // desktop's double-click teleport (LLToolPie::teleportToClickedLocation, which refuses objects with a
            // click action and the resident's own avatar, and honours RLV): its hover pick taken fresh at the pointer
            updatePointer(true);
            if (gPtr.aim != Aim::WORLD || !gPtr.pos_ok) break;
            const LLVector2 sc = gViewerWindow->getDisplayScale();
            LLToolPie* pie = LLToolPie::getInstance();
            pie->handleHover(ll_round(gPtr.pos.mX / sc.mV[VX]), ll_round(gPtr.pos.mY / sc.mV[VY]), MASK_NONE);
            const bool went = pie->teleportToClickedLocation();
            if (gDebugStats)   // [VR LEAN] debug only, one line per double press
                LL_INFOS("WolfVR") << "pointer teleport at " << gPtr.pos.mX << "," << gPtr.pos.mY << ": pick type "
                                   << (S32)pie->getHoverPick().mPickType << ", " << (went ? "going" : "refused") << LL_ENDL;
            break;
        }
        case T::TEXT:
        {
            const LLWString w = utf8str_to_wstring(e.text);
            for (llwchar c : w)
            {
                if (c >= 32) gViewerWindow->handleUnicodeChar(c, MASK_NONE);
            }
            break;
        }
        }
    }
}
}
