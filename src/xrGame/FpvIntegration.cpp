#include "StdAfx.h"
#include "FpvIntegration.h"

#ifdef XRAY_LIBFPV_ENABLED

#include "Actor.h"
#include "Level.h"
#include "MainMenu.h"
#include "UIGameCustom.h"
#include "xrEngine/CameraManager.h"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "xrEngine/IInputReceiver.h"
#include "xrEngine/xr_input.h"
#include "xrEngine/xr_level_controller.h"
#include "xrMaterialSystem/GameMtlLib.h"
#include "xrSound/Sound.h"
#include "libfpv.h"
#include "glad/gl.h"
#include "imgui.h"

#define FPV_RENDER_GL3_IMPLEMENTATION
#include "fpv_render_gl3.h"
#define FPV_VIDEO_GL3_IMPLEMENTATION
#include "fpv_video_gl3.h"

#include <atomic>
#include <array>

extern bool g_bDisableAllInput;

namespace FpvIntegration
{
namespace
{
fpv_drone* drone = nullptr;
CActor* pilot = nullptr;
CLevel* activeLevel = nullptr;
fpv_drone_desc spawn{};
fpv_frame frame{};
double initialSimTime = -1.0;
double nextLogTime = 0.0;
u32 lastFrame = u32(-1);
SDL_AudioDeviceID audioDevice = 0;
std::atomic<float> audioGain{1.0f};

enum DroneAction : uint32_t
{
    ResetDroneAction = 1,
    RecallDroneAction = 2,
};

std::array<bool, 512> forwardedKeys{};
std::array<bool, MOUSE_MAX> consumedInput{};
bool mouseForOverlay = false;
bool previousMouseGrab = false;
bool flightMouseGrab = false;
Ivector2 previousMousePosition{};

class DroneInputReceiver final : public IInputReceiver
{
public:
    void IR_OnDeactivate() override;
    void IR_OnKeyboardPress(int key) override;
    void IR_OnKeyboardRelease(int key) override;
    void IR_OnMousePress(int button) override;
    void IR_OnMouseRelease(int button) override;
    void IR_OnMouseWheel(float x, float y) override;
    void IR_OnMouseMove(int x, int y) override;
    void IR_OnTextInput(pcstr text) override;
};

DroneInputReceiver droneInput;

struct FpvTexture
{
    GLuint name = 0;
    uint32_t revision = 0;
};

// Font textures are reused across flights and belong to the game's GL context.
// The context owns their lifetime, including when the renderer is recreated.
SDL_GLContext osdContext = nullptr;
FpvTexture fpvTextures[FPV_TEXTURE_OSD_FONT_HD + 1];
fpv_video_gl3 videoRenderer{};
fpv_gl3 videoUi{};
SDL_GLContext videoContext = nullptr;
GLuint sceneTexture = 0;
bool videoReady = false;

bool InitVideo()
{
    const auto context = SDL_GL_GetCurrentContext();
    if (!context)
        return false;
    if (videoContext == context && videoReady)
    {
        videoRenderer.have = 0;
        return true;
    }

    std::free(videoRenderer.osd_pixels);
    videoContext = context;
    videoRenderer = {};
    videoUi = {};
    sceneTexture = 0;
    GLint texture, vao, arrayBuffer;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBuffer);
    videoReady = fpv_video_gl3_init(&videoRenderer) && fpv_gl3_init(&videoUi);
    if (!videoReady)
    {
        fpv_video_gl3_shutdown(&videoRenderer);
        fpv_gl3_shutdown(&videoUi);
        Msg("[libfpv] Video effects unavailable: OpenGL shader initialisation failed.");
    }
    glBindVertexArray(static_cast<GLuint>(vao));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(arrayBuffer));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture));
    return videoReady;
}

void DrawVideo(const ImDrawList*, const ImDrawCmd*)
{
    if (!drone || !videoReady || SDL_GL_GetCurrentContext() != videoContext)
        return;
    const auto& io = ImGui::GetIO();
    const int width = static_cast<int>(io.DisplaySize.x * io.DisplayFramebufferScale.x);
    const int height = static_cast<int>(io.DisplaySize.y * io.DisplayFramebufferScale.y);
    if (width <= 0 || height <= 0)
        return;

    GLint oldActive, oldTexture, unpackBuffer, alignment, rowLength, skipRows, skipPixels;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActive);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpackBuffer);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &rowLength);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS, &skipRows);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS, &skipPixels);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    if (!sceneTexture)
        glGenTextures(1, &sceneTexture);
    glBindTexture(GL_TEXTURE_2D, sceneTexture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, width, height, 0);
    fpv_video_gl3_draw(&videoRenderer, &videoUi, &frame, sceneTexture, width, height, width, height,
        !(frame.flags & FPV_DRONE_OSD_DISABLED));
    glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, rowLength);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, skipRows);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, skipPixels);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, static_cast<GLuint>(unpackBuffer));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(oldTexture));
    glActiveTexture(static_cast<GLenum>(oldActive));
}

GLuint UploadTexture(uint64_t id)
{
    if (id < FPV_TEXTURE_OVERLAY_FONT || id > FPV_TEXTURE_OSD_FONT_HD)
        return 0;
    fpv_texture font{};
    if (fpv_texture_get(id, &font) != FPV_OK)
        return 0;

    auto& texture = fpvTextures[id];
    if (texture.name && texture.revision == font.revision)
        return texture.name;

    // Resolve the GL calls through SDL so xrGame does not acquire a dependency
    // on private renderer symbols. Preserve its texture and pixel-upload state.
    const auto getInteger = reinterpret_cast<PFNGLGETINTEGERVPROC>(SDL_GL_GetProcAddress("glGetIntegerv"));
    const auto genTextures = reinterpret_cast<PFNGLGENTEXTURESPROC>(SDL_GL_GetProcAddress("glGenTextures"));
    const auto bindTexture = reinterpret_cast<PFNGLBINDTEXTUREPROC>(SDL_GL_GetProcAddress("glBindTexture"));
    const auto texParameter = reinterpret_cast<PFNGLTEXPARAMETERIPROC>(SDL_GL_GetProcAddress("glTexParameteri"));
    const auto pixelStore = reinterpret_cast<PFNGLPIXELSTOREIPROC>(SDL_GL_GetProcAddress("glPixelStorei"));
    const auto texImage = reinterpret_cast<PFNGLTEXIMAGE2DPROC>(SDL_GL_GetProcAddress("glTexImage2D"));
    const auto bindBuffer = reinterpret_cast<PFNGLBINDBUFFERPROC>(SDL_GL_GetProcAddress("glBindBuffer"));
    if (!getInteger || !genTextures || !bindTexture || !texParameter || !pixelStore || !texImage || !bindBuffer)
        return 0;

    GLint oldTexture, oldBuffer, oldAlignment, oldRowLength, oldSkipRows, oldSkipPixels;
    getInteger(GL_TEXTURE_BINDING_2D, &oldTexture);
    getInteger(GL_PIXEL_UNPACK_BUFFER_BINDING, &oldBuffer);
    getInteger(GL_UNPACK_ALIGNMENT, &oldAlignment);
    getInteger(GL_UNPACK_ROW_LENGTH, &oldRowLength);
    getInteger(GL_UNPACK_SKIP_ROWS, &oldSkipRows);
    getInteger(GL_UNPACK_SKIP_PIXELS, &oldSkipPixels);

    if (!texture.name)
        genTextures(1, &texture.name);
    bindTexture(GL_TEXTURE_2D, texture.name);
    const GLint filter = id == FPV_TEXTURE_OSD_FONT ? GL_NEAREST : GL_LINEAR;
    texParameter(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    texParameter(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    texParameter(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    bindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    pixelStore(GL_UNPACK_ALIGNMENT, 1);
    pixelStore(GL_UNPACK_ROW_LENGTH, 0);
    pixelStore(GL_UNPACK_SKIP_ROWS, 0);
    pixelStore(GL_UNPACK_SKIP_PIXELS, 0);
    texImage(GL_TEXTURE_2D, 0, GL_RGBA8, font.width, font.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, font.rgba);
    texture.revision = font.revision;

    pixelStore(GL_UNPACK_ALIGNMENT, oldAlignment);
    pixelStore(GL_UNPACK_ROW_LENGTH, oldRowLength);
    pixelStore(GL_UNPACK_SKIP_ROWS, oldSkipRows);
    pixelStore(GL_UNPACK_SKIP_PIXELS, oldSkipPixels);
    bindBuffer(GL_PIXEL_UNPACK_BUFFER, oldBuffer);
    bindTexture(GL_TEXTURE_2D, oldTexture);
    return texture.name;
}

void DrawData(const fpv_draw_data* data, ImGuiViewport* viewport)
{
    if (!data)
        return;

    // Submit libfpv's exact triangles to OpenXRay's own ImGui renderer. Its
    // foreground layer is drawn over the completed 3D frame.
    auto* draw = ImGui::GetForegroundDrawList(viewport);
    const ImVec2 origin = viewport->Pos;
    for (uint32_t i = 0; i < data->list_count; ++i)
    {
        const auto& list = data->lists[i];
        for (uint32_t c = 0; c < list.command_count; ++c)
        {
            const auto& command = list.commands[c];
            const auto texture = UploadTexture(command.texture_id);
            if (!texture || !command.index_count)
                continue;

            draw->PushTexture(static_cast<ImTextureID>(texture));
            draw->PushClipRect(ImVec2(origin.x + command.clip_rect[0], origin.y + command.clip_rect[1]),
                ImVec2(origin.x + command.clip_rect[2], origin.y + command.clip_rect[3]), true);

            // Limit batches to fit ImGui's default 16-bit index type. Each
            // batch contains complete triangles and uses ImGui's vertex offset.
            for (uint32_t offset = 0; offset < command.index_count;)
            {
                const auto count = std::min(30000u, command.index_count - offset);
                draw->PrimReserve(count, count);
                for (uint32_t j = 0; j < count; ++j)
                {
                    const auto& vertex = list.vertices[list.indices[command.index_offset + offset + j] + command.vertex_offset];
                    draw->PrimVtx(ImVec2(origin.x + vertex.pos[0], origin.y + vertex.pos[1]),
                        ImVec2(vertex.uv[0], vertex.uv[1]), vertex.color);
                }
                offset += count;
            }

            draw->PopClipRect();
            draw->PopTexture();
        }
    }
}

void DrawInterface()
{
    const auto context = SDL_GL_GetCurrentContext();
    if (!context || !ImGui::GetCurrentContext())
        return;

    if (context != osdContext)
    {
        osdContext = context;
        for (auto& texture : fpvTextures)
            texture = {};
    }

    auto* viewport = ImGui::GetMainViewport();
    if (viewport->Size.x <= 0.0f || viewport->Size.y <= 0.0f)
        return;

    if (videoReady && SDL_GL_GetCurrentContext() == videoContext)
    {
        auto* draw = ImGui::GetForegroundDrawList(viewport);
        draw->AddCallback(DrawVideo, nullptr);
        draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    }
    else if (!(frame.flags & FPV_DRONE_OSD_DISABLED))
    {
        // Request the HD atlas beforehand so libfpv uses the correct glyphs.
        UploadTexture(FPV_TEXTURE_OSD_FONT_HD);
        DrawData(fpv_osd_draw_data(&frame, viewport->Size.x, viewport->Size.y, FPV_OSD_STYLE_ANALOG), viewport);
    }

    fpv_overlay_set_display(viewport->Size.x, viewport->Size.y, 1.0f);
    if (fpv_overlay_wants_input())
    {
        int x, y;
        SDL_GetMouseState(&x, &y);
        fpv_overlay_mouse_move(static_cast<float>(x), static_cast<float>(y));
    }
    DrawData(fpv_overlay_render(Device.fTimeDeltaReal), viewport);
}

void SDLCALL AudioCallback(void*, Uint8* stream, int length)
{
    SDL_memset(stream, 0, length);
    const auto frames = static_cast<uint32_t>(length / (2 * sizeof(float)));
    auto* samples = reinterpret_cast<float*>(stream);
    const auto written = fpv_audio_read(samples, frames);
    const float gain = audioGain.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < written * 2; ++i)
        samples[i] *= gain;
}

void StartAudio()
{
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
    {
        Msg("[libfpv] Audio initialisation failed: %s", SDL_GetError());
        return;
    }

    SDL_AudioSpec desired{};
    desired.freq = 48000;
    desired.format = AUDIO_F32SYS;
    desired.channels = 2;
    desired.samples = 512;
    desired.callback = AudioCallback;

    SDL_AudioSpec obtained{};
    audioDevice = SDL_OpenAudioDevice(nullptr, 0, &desired, &obtained, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!audioDevice)
    {
        Msg("[libfpv] Could not open the audio device: %s", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return;
    }

    if (fpv_audio_configure(obtained.freq, obtained.channels) != FPV_OK)
    {
        Msg("[libfpv] Audio configuration failed: %s", fpv_last_error());
        SDL_CloseAudioDevice(audioDevice);
        audioDevice = 0;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return;
    }

    audioGain.store(std::clamp(psSoundVEffects * psSoundVFactor, 0.0f, 1.0f), std::memory_order_relaxed);
    SDL_PauseAudioDevice(audioDevice, 0);
    Msg("[libfpv] Audio started: %d Hz stereo, SDL %s.", obtained.freq, SDL_GetCurrentAudioDriver());
}

void StopAudio()
{
    if (!audioDevice)
        return;

    // Closing the SDL device waits for the callback to finish before libfpv is torn down.
    SDL_CloseAudioDevice(audioDevice);
    audioDevice = 0;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

void ReleaseForwardedInput()
{
    for (size_t key = 0; key < forwardedKeys.size(); ++key)
    {
        if (forwardedKeys[key])
            fpv_input_key(static_cast<int>(key), 0);
    }
    forwardedKeys.fill(false);
    for (int button = 0; button < 3; ++button)
        fpv_overlay_mouse_button(button, 0);
}

void SyncOverlayMouse(bool open)
{
    if (!pInput || mouseForOverlay == open)
        return;

    ReleaseForwardedInput();
    if (open)
    {
        previousMouseGrab = pInput->InputIsGrabbed();
        pInput->iGetAsyncMousePos(previousMousePosition);
        pInput->GrabInput(false);
        pInput->ShowCursor(false); // libfpv draws its own cursor.
        pInput->EnableTextInput();
    }
    else
    {
        pInput->DisableTextInput();
        if (Device.b_is_InFocus)
            pInput->iSetMousePos(previousMousePosition);
        pInput->GrabInput(previousMouseGrab && Device.b_is_InFocus);
    }
    mouseForOverlay = open;
    Msg("[libfpv] Settings %s.", open ? "opened" : "closed");
}

void ResetDrone()
{
    const auto repaired = fpv_drone_repair(drone);
    if (repaired != FPV_OK)
        Msg("[libfpv] Drone repair failed: %s", fpv_last_error());
    if (fpv_drone_reset(drone, spawn.position, spawn.rotation) != FPV_OK)
        Msg("[libfpv] Drone reset failed: %s", fpv_last_error());
    else
        Msg("[libfpv] Drone reset to launch position.");
}

void RegisterControls()
{
    const fpv_control_desc controls[] = {
        { sizeof(fpv_control_desc), ResetDroneAction, "stalker-fpv.reset", "Repair and reset drone",
            FPV_CONTROL_INSTANT, FPV_KEY_NONE, FPV_GAMEPAD_NONE },
        { sizeof(fpv_control_desc), RecallDroneAction, "stalker-fpv.recall", "Recall drone",
            FPV_CONTROL_INSTANT, FPV_KEY_NONE, FPV_GAMEPAD_NONE },
    };
    if (fpv_controls_set(controls, std::size(controls)) != FPV_OK)
        Msg("[libfpv] Could not register game controls: %s", fpv_last_error());
    fpv_overlay_set_action(ResetDroneAction, "Repair and reset drone");
    fpv_overlay_set_action(RecallDroneAction, "Recall drone");
}

void PollActions()
{
    uint32_t resetPresses = 0, recallPresses = 0;
    fpv_control_poll(ResetDroneAction, &resetPresses);
    fpv_control_poll(RecallDroneAction, &recallPresses);
    if (fpv_overlay_wants_input())
        resetPresses = recallPresses = 0;

    // Buttons in the Fly tab also work while the settings window is open.
    while (const uint32_t action = fpv_overlay_poll_action())
    {
        if (action == ResetDroneAction)
            ++resetPresses;
        else if (action == RecallDroneAction)
            ++recallPresses;
    }

    if (recallPresses)
        Stop();
    else if (resetPresses)
        ResetDrone();
}

Fvector Vector(const float values[3])
{
    return Fvector().set(values[0], values[1], values[2]);
}

void CopyVector(float values[3], const Fvector& vector)
{
    values[0] = vector.x;
    values[1] = vector.y;
    values[2] = vector.z;
}

void LogMessage(void*, fpv_log_level, const char* message)
{
    Msg("[libfpv] %s", message);
}

// libfpv calls this on the game thread. Only solid static level geometry is
// considered for the initial integration.
int Raycast(void* user, const float origin[3], const float direction[3],
    float maxDistance, fpv_raycast_hit* hit)
{
    auto& space = static_cast<CLevel*>(user)->ObjectSpace;
    const Fvector dir = Vector(direction);
    Fvector start = Vector(origin);
    float travelled = 0.0f;

    for (int attempt = 0; attempt < 16 && travelled < maxDistance; ++attempt)
    {
        collide::rq_result result{};
        if (!space.RayPick(start, dir, maxDistance - travelled, collide::rqtStatic, result, nullptr))
            return 0;

        const auto& triangle = space.GetStaticTris()[result.element];
        if (GMLib.GetMaterialByIdx(triangle.material)->Flags.is(SGameMtl::flPassable))
        {
            travelled += result.range + 0.002f;
            start.mad(Vector(origin), dir, travelled);
            continue;
        }

        const auto* vertices = space.GetStaticVerts();
        Fvector normal;
        normal.mknormal(vertices[triangle.verts[0]], vertices[triangle.verts[1]], vertices[triangle.verts[2]]);
        if (normal.dotproduct(dir) > 0.0f)
            normal.invert();

        hit->distance = travelled + result.range;
        CopyVector(hit->normal, normal);
        hit->material = 0;
        hit->object_id = 0;
        return 1;
    }

    return 0;
}

bool FindSpawn(CLevel& level, CActor& actor)
{
    Fvector feet = actor.Position();
    Fvector heading = actor.XFORM().k;
    heading.y = 0.0f;
    heading.normalize_safe();

    Fvector origin = feet;
    origin.y += 1.5f;
    float originArray[3];
    float headingArray[3];
    CopyVector(originArray, origin);
    CopyVector(headingArray, heading);
    fpv_raycast_hit hit{};
    float distance = 2.0f;
    if (Raycast(&level, originArray, headingArray, distance, &hit))
        distance = std::max(0.0f, hit.distance - 0.4f);

    origin.mad(heading, distance);
    CopyVector(originArray, origin);
    const float down[3] = { 0.0f, -1.0f, 0.0f };
    if (!Raycast(&level, originArray, down, 5.0f, &hit))
        return false;

    origin.y -= hit.distance - 0.04f;
    fpv_drone_desc_defaults(&spawn);
    CopyVector(spawn.position, origin);
    CopyVector(spawn.pilot_position, feet);
    const float halfHeading = std::atan2(heading.x, heading.z) * 0.5f;
    spawn.rotation[1] = std::sin(halfHeading);
    spawn.rotation[3] = std::cos(halfHeading);
    return true;
}

bool Start(CLevel& level)
{
    if (!pInput || pInput->CurrentIR() != &level ||
        !level.bReady || Device.dwPrecacheFrame || Device.Paused() ||
        !IsGameTypeSingle() || level.IsDemoPlay() ||
        !CurrentGameUI() || CurrentGameUI()->TopInputReceiver())
        return false;

    auto* actor = smart_cast<CActor*>(level.CurrentEntity());
    if (!actor || level.CurrentViewEntity() != actor || !actor->g_Alive() || !FindSpawn(level, *actor))
    {
        Msg("[libfpv] Cannot deploy the drone here. Try standing on open ground.");
        return false;
    }

    char dataDir[1024];
    if (fpv_shared_data_dir(dataDir, sizeof(dataDir)) != FPV_OK)
    {
        Msg("[libfpv] Could not find the shared settings folder: %s", fpv_last_error());
        return false;
    }

    fpv_global_config config;
    fpv_global_config_defaults(&config);
    config.data_dir = dataDir;
    config.coords = fpv_coords_preset(FPV_COORDS_Y_UP_LEFT_HANDED, 1.0f);
    if (InitVideo())
        config.flags |= FPV_INIT_VIDEO_FEED;
    else
        config.flags |= FPV_INIT_NO_LENS_DISTORTION;
    config.log = LogMessage;
    config.host_name = "stalker-fpv";
    config.host_title = "libfpv for S.T.A.L.K.E.R.";
    config.host_build = "OpenXRay prototype";

    if (fpv_global_init(&config) != FPV_OK)
    {
        Msg("[libfpv] Initialisation failed: %s", fpv_last_error());
        return false;
    }
    if (videoReady)
    {
        fpv_texture hdFont{};
        fpv_texture_get(FPV_TEXTURE_OSD_FONT_HD, &hdFont);
    }

    fpv_world_set_raycast_callback(Raycast, &level);
    fpv_drone* newDrone = nullptr;
    if (fpv_drone_create(&spawn, &newDrone) != FPV_OK)
    {
        Msg("[libfpv] Drone creation failed: %s", fpv_last_error());
        fpv_world_set_raycast_callback(nullptr, nullptr);
        fpv_global_terminate();
        return false;
    }

    fpv_gps_set_home(spawn.pilot_position);
    fpv_set_view(FPV_VIEW_FPV);
    RegisterControls();
    StartAudio();

    // Release held gameplay inputs before activating the drone receiver.
    // Inputs left down during the handoff need a fresh press in either mode.
    for (int key = 0; key < MOUSE_MAX; ++key)
    {
        if (pInput->iGetAsyncKeyState(key))
        {
            level.IR_OnKeyboardRelease(key);
            consumedInput[key] = true;
        }
    }
    actor->IR_OnKeyboardRelease(kWPN_FIRE);
    actor->IR_OnKeyboardRelease(kJUMP);
    actor->SetWishfulBodyState(0);
    flightMouseGrab = pInput->InputIsGrabbed();
    pInput->ResetInputState();

    drone = newDrone;
    pilot = actor;
    activeLevel = &level;
    frame = {};
    frame.struct_size = sizeof(frame);
    initialSimTime = -1.0;
    nextLogTime = 0.0;
    lastFrame = u32(-1);
    pInput->iCapture(&droneInput);
    Msg("[libfpv] Drone deployed at (%.2f, %.2f, %.2f). F8 settings; F7 or Escape recalls it; R resets it.",
        spawn.position[0], spawn.position[1], spawn.position[2]);
    return true;
}

int FlightKey(int key)
{
    if (key >= SDL_SCANCODE_A && key <= SDL_SCANCODE_Z)
        return 'A' + key - SDL_SCANCODE_A;
    if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_9)
        return '1' + key - SDL_SCANCODE_1;
    if (key >= SDL_SCANCODE_F1 && key <= SDL_SCANCODE_F12)
        return FPV_KEY_F1 + key - SDL_SCANCODE_F1;

    switch (key)
    {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_TAB: return FPV_KEY_TAB;
    case SDL_SCANCODE_RETURN: return FPV_KEY_ENTER;
    case SDL_SCANCODE_KP_ENTER: return FPV_KEY_ENTER;
    case SDL_SCANCODE_ESCAPE: return FPV_KEY_ESCAPE;
    case SDL_SCANCODE_SPACE: return FPV_KEY_SPACE;
    case SDL_SCANCODE_UP: return FPV_KEY_UP;
    case SDL_SCANCODE_DOWN: return FPV_KEY_DOWN;
    case SDL_SCANCODE_LEFT: return FPV_KEY_LEFT;
    case SDL_SCANCODE_RIGHT: return FPV_KEY_RIGHT;
    case SDL_SCANCODE_PAGEUP: return FPV_KEY_PAGE_UP;
    case SDL_SCANCODE_PAGEDOWN: return FPV_KEY_PAGE_DOWN;
    case SDL_SCANCODE_HOME: return FPV_KEY_HOME;
    case SDL_SCANCODE_END: return FPV_KEY_END;
    case SDL_SCANCODE_INSERT: return FPV_KEY_INSERT;
    case SDL_SCANCODE_DELETE: return FPV_KEY_DELETE;
    case SDL_SCANCODE_BACKSPACE: return FPV_KEY_BACKSPACE;
    case SDL_SCANCODE_LSHIFT: return FPV_KEY_LSHIFT;
    case SDL_SCANCODE_RSHIFT: return FPV_KEY_RSHIFT;
    case SDL_SCANCODE_LCTRL: return FPV_KEY_LCTRL;
    case SDL_SCANCODE_RCTRL: return FPV_KEY_RCTRL;
    case SDL_SCANCODE_LALT: return FPV_KEY_LALT;
    case SDL_SCANCODE_RALT: return FPV_KEY_RALT;
    default: return FPV_KEY_NONE;
    }
}

void ForwardKey(int key, bool pressed)
{
    const int mapped = FlightKey(key);
    if (mapped == FPV_KEY_NONE || forwardedKeys[mapped] == pressed)
        return;

    forwardedKeys[mapped] = pressed;
    fpv_input_key(mapped, pressed);
    SyncOverlayMouse(fpv_overlay_wants_input());
}

void ForwardMouseButton(int button, bool pressed)
{
    if (!fpv_overlay_wants_input())
        return;

    int mapped = -1;
    if (button == MOUSE_1) mapped = 0;
    else if (button == MOUSE_2) mapped = 1;
    else if (button == MOUSE_3) mapped = 2;
    if (mapped < 0)
        return;

    int x, y;
    SDL_GetMouseState(&x, &y);
    fpv_overlay_mouse_move(static_cast<float>(x), static_cast<float>(y));
    fpv_overlay_mouse_button(mapped, pressed);
}

void DroneInputReceiver::IR_OnDeactivate()
{
    ReleaseForwardedInput();
    SyncOverlayMouse(false);
    pInput->ResetInputState();
}

void DroneInputReceiver::IR_OnKeyboardPress(int key)
{
    if (activeLevel)
        OnKey(*activeLevel, key, true);
}

void DroneInputReceiver::IR_OnKeyboardRelease(int key)
{
    if (activeLevel)
        OnKey(*activeLevel, key, false);
}

void DroneInputReceiver::IR_OnMousePress(int button)
{
    if (button > MOUSE_INVALID && button < MOUSE_MAX)
        consumedInput[button] = true;
    ForwardMouseButton(button, true);
}
void DroneInputReceiver::IR_OnMouseRelease(int button)
{
    if (button > MOUSE_INVALID && button < MOUSE_MAX)
        consumedInput[button] = false;
    ForwardMouseButton(button, false);
}
void DroneInputReceiver::IR_OnMouseWheel(float x, float y)
{
    if (fpv_overlay_wants_input())
        fpv_overlay_mouse_wheel(x, y);
}
void DroneInputReceiver::IR_OnMouseMove(int x, int y)
{
    if (frame.camera_kind == FPV_CAMERA_FREE && !fpv_overlay_wants_input())
        fpv_input_mouse_look(static_cast<float>(x), static_cast<float>(y));
}
void DroneInputReceiver::IR_OnTextInput(pcstr text)
{
    if (fpv_overlay_wants_input())
        fpv_overlay_text(text);
}
}

bool Active()
{
    return drone != nullptr;
}

void Stop()
{
    if (!Active())
        return;

    StopAudio();
    fpv_overlay_set_open(0);
    SyncOverlayMouse(false);
    ReleaseForwardedInput();

    // The level's activation callback can dispatch keys immediately. Mark
    // the drone inactive before returning input to that receiver.
    fpv_drone* recalledDrone = drone;
    drone = nullptr;
    pilot = nullptr;
    if (pInput && activeLevel)
    {
        if (pInput->CurrentIR() == &droneInput)
            pInput->GrabInput(flightMouseGrab && Device.b_is_InFocus);
        pInput->iRelease(&droneInput);
    }
    activeLevel = nullptr;
    fpv_drone_delete(recalledDrone);
    fpv_world_set_raycast_callback(nullptr, nullptr);
    fpv_global_terminate();
    Msg("[libfpv] Drone recalled.");
}

bool OnKey(CLevel& level, int key, bool pressed)
{
    // A key or click captured by the drone may be released after recall.
    // Consume that matching release before the player receives input again.
    if (key >= 0 && key < MOUSE_MAX)
    {
        if (!Active() && !pressed && consumedInput[key])
        {
            consumedInput[key] = false;
            return true;
        }
        consumedInput[key] = Active() && pressed;
    }

    if (key == SDL_SCANCODE_F7)
    {
        if (pressed)
        {
            if (Active())
                Stop();
            else
                Start(level);
        }
        return true;
    }

    if (!Active())
        return false;

    if (fpv_overlay_wants_input())
    {
        ForwardKey(key, pressed);
        return true;
    }

    if (pressed && key == SDL_SCANCODE_ESCAPE)
        Stop();
    else if (pressed && key == SDL_SCANCODE_R)
        ResetDrone();
    else
        ForwardKey(key, pressed);

    return true;
}

void UpdateCamera(CActor& actor)
{
    if (!Active() || &actor != pilot)
        return;

    if (!actor.g_Alive() || g_bDisableAllInput || !pInput || pInput->CurrentIR() != &droneInput ||
        Level().CurrentEntity() != pilot ||
        Level().CurrentViewEntity() != pilot || !Device.b_is_Active || Device.IsAnselActive)
    {
        Stop();
        return;
    }

    if (Device.dwPrecacheFrame || Device.Paused() || Device.dwFrame == lastFrame)
        return;
    lastFrame = Device.dwFrame;

    audioGain.store(std::clamp(psSoundVEffects * psSoundVFactor, 0.0f, 1.0f), std::memory_order_relaxed);
    float pilotPosition[3];
    CopyVector(pilotPosition, actor.Position());
    fpv_drone_set_pilot_position(drone, pilotPosition);
    if (fpv_drone_tick(drone, Device.fTimeDeltaReal, &frame) != FPV_OK)
    {
        Msg("[libfpv] Simulation update failed: %s", fpv_last_error());
        Stop();
        return;
    }

    // Only live frames can contain the previous simulation pose at startup.
    // Replay timestamps belong to the recording and can jump backwards.
    if (!(frame.flags & FPV_DRONE_REPLAY))
    {
        if (initialSimTime < 0.0)
            initialSimTime = frame.sim_time;
        if (frame.sim_time < initialSimTime + 0.05)
            return;
    }

    if (frame.sim_time >= nextLogTime)
    {
        Msg("[libfpv] Position (%.2f, %.2f, %.2f), %.1f km/h, armed=%d, %s",
            frame.position[0], frame.position[1], frame.position[2], frame.speed_kmh,
            !!(frame.flags & FPV_DRONE_ARMED), frame.arming_disable_text);
        nextLogTime = frame.sim_time + 1.0;
    }

    const auto& camera = frame.camera;
    Device.vCameraPosition = Vector(camera.position);
    Device.vCameraDirection = Vector(camera.forward);
    Device.vCameraTop = Vector(camera.up);
    Device.vCameraRight = Vector(camera.right);
    Device.mView.build_camera_dir(Device.vCameraPosition, Device.vCameraDirection, Device.vCameraTop);
    Device.fFOV = camera.fov_y_degrees;
    Device.fASPECT = Device.fHeight_2 / Device.fWidth_2;
    Device.mProject.build_projection(deg2rad(Device.fFOV), Device.fASPECT,
        std::max(camera.near_plane, 0.01f), g_pGamePersistent->Environment().CurrentEnv.far_plane);
    CCameraManager::ResetPP();
    DrawInterface();
    SyncOverlayMouse(fpv_overlay_wants_input());
    PollActions();
}
}

#else

namespace FpvIntegration
{
bool Active() { return false; }
bool OnKey(CLevel&, int, bool) { return false; }
void UpdateCamera(CActor&) {}
void Stop() {}
}

#endif
