#include <platform/pc/sdl/crt_tube.hpp>
#include <base/log.hpp>
#include <platform/pc/sdl/crt_decoder.hpp>
#include <platform/pc/sdl/crt_shaders.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace mite {

// Finer stripes than this are left out, as a screen's pixels would beat against them
static constexpr float MIN_PIXELS_PER_TRIAD = 3;
static constexpr float PI = (float)(crt::TAU / 2);
static constexpr u32 FRAME_BYTES = CrtDecoder::POINTS * CrtDecoder::LINES * sizeof(u32);

struct BeamUniforms final
{
    float spot_dark, spot_white;
    float half_gamma;
    s32 radius;
};

struct FaceUniforms final
{
    float to_srgb[3][4];
    float spot_dark, spot_white;
    float pixel_lines;
    float triads_per_pixel;
    float mask_swing;
    float lines;
    float screen_light;
    float padding;
};

bool CrtTube::create(SDL_Renderer* renderer)
{
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(renderer);
    if (device == nullptr || (SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_SPIRV) == 0) {
        return false;
    }
    renderer_ = renderer;
    auto shader = [&](const u8* code, size_t size) {
        SDL_GPUShaderCreateInfo info = {};
        info.code = code;
        info.code_size = size;
        info.entrypoint = "main";
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.num_samplers = 1;
        info.num_uniform_buffers = 1;
        return SDL_CreateGPUShader(device, &info);
    };
    auto state = [&](SDL_GPUShader* fragment) {
        SDL_GPURenderStateCreateInfo info = {};
        info.fragment_shader = fragment;
        return fragment != nullptr ? SDL_CreateGPURenderState(renderer_, &info) : nullptr;
    };
    beam_shader_ = shader(CRT_BEAM_SPIRV, sizeof(CRT_BEAM_SPIRV));
    face_shader_ = shader(CRT_FACE_SPIRV, sizeof(CRT_FACE_SPIRV));
    beam_state_ = state(beam_shader_);
    face_state_ = state(face_shader_);
    // Uploaded through upload_ rather than SDL_UpdateTexture(), which makes a new buffer each time: static,
    // as SDL would keep a copy of a streaming texture's pixels
    for (SDL_Texture*& drive : drive_) {
        drive = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ABGR2101010, SDL_TEXTUREACCESS_STATIC, CrtDecoder::POINTS, CrtDecoder::LINES);
        if (drive != nullptr) {
            SDL_SetTextureScaleMode(drive, SDL_SCALEMODE_NEAREST);
        }
    }
    beam_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_TEXTUREACCESS_TARGET, CrtDecoder::POINTS, CrtDecoder::LINES);
    if (beam_ != nullptr) {
        SDL_SetTextureScaleMode(beam_, SDL_SCALEMODE_LINEAR);
        SDL_SetTextureBlendMode(beam_, SDL_BLENDMODE_NONE);
    }
    SDL_GPUTransferBufferCreateInfo upload = {};
    upload.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload.size = MAX_FRAMES * FRAME_BYTES;
    upload_ = SDL_CreateGPUTransferBuffer(device, &upload);
    if (beam_state_ == nullptr || face_state_ == nullptr || std::ranges::find(drive_, nullptr) != std::end(drive_) || beam_ == nullptr ||
        upload_ == nullptr) {
        MITE_LOGW("No CRT picture: %s", SDL_GetError());
        destroy();
        return false;
    }
    // each frame's light is mixed into the average of those before
    SDL_SetTextureBlendMode(drive_[0], SDL_BLENDMODE_NONE);
    for (u32 i = 1; i < MAX_FRAMES; i++) {
        SDL_SetTextureBlendMode(drive_[i], SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaModFloat(drive_[i], 1.0f / (float)(i + 1));
    }
    return true;
}

void CrtTube::destroy()
{
    if (renderer_ == nullptr) {
        return;
    }
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(renderer_);
    for (SDL_Texture*& texture : drive_) {
        if (texture != nullptr) {
            SDL_DestroyTexture(texture);
            texture = nullptr;
        }
    }
    if (beam_ != nullptr) {
        SDL_DestroyTexture(beam_);
        beam_ = nullptr;
    }
    for (SDL_GPURenderState* state : {beam_state_, face_state_}) {
        if (state != nullptr) {
            SDL_DestroyGPURenderState(state);
        }
    }
    beam_state_ = face_state_ = nullptr;
    for (SDL_GPUShader* shader : {beam_shader_, face_shader_}) {
        if (shader != nullptr) {
            SDL_ReleaseGPUShader(device, shader);
        }
    }
    beam_shader_ = face_shader_ = nullptr;
    if (upload_ != nullptr) {
        SDL_ReleaseGPUTransferBuffer(device, upload_);
        upload_ = nullptr;
    }
    renderer_ = nullptr;
}

void CrtTube::set_tv(const crt::Tv& tv)
{
    tv_ = tv;
    const double points_per_spot = tv.spot_across * CrtDecoder::POINTS_PER_DOT;
    BeamUniforms beam = {
        .spot_dark = (float)(tv.spot_dark * points_per_spot),
        .spot_white = (float)(tv.spot_white * points_per_spot),
        .half_gamma = (float)(crt::TUBE_GAMMA / 2),
        .radius = (s32)std::ceil(3.5 * tv.spot_white * points_per_spot),
    };
    SDL_SetGPURenderStateFragmentUniforms(beam_state_, 0, &beam, sizeof(beam));
}

void CrtTube::draw(const u32* const* frames, u32 count, const SDL_FRect& where)
{
    // Submitted now, so ahead of the renderer's commands, which go at the present. Cycled, so that neither
    // waits for the GPU to finish the last picture.
    SDL_GPUDevice* device = SDL_GetGPURendererDevice(renderer_);
    auto* upload = static_cast<u8*>(SDL_MapGPUTransferBuffer(device, upload_, true));
    SDL_GPUCommandBuffer* commands = upload != nullptr ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
    if (commands == nullptr) {
        MITE_LOGF("CRT upload failed: %s", SDL_GetError());
        abort();
    }
    for (u32 i = 0; i < count; i++) {
        memcpy(upload + i * FRAME_BYTES, frames[i], FRAME_BYTES);
    }
    SDL_UnmapGPUTransferBuffer(device, upload_);
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
    for (u32 i = 0; i < count; i++) {
        SDL_GPUTextureTransferInfo from = {};
        from.transfer_buffer = upload_;
        from.offset = i * FRAME_BYTES;
        SDL_GPUTextureRegion to = {};
        to.texture = static_cast<SDL_GPUTexture*>(SDL_GetPointerProperty(SDL_GetTextureProperties(drive_[i]), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
        to.w = CrtDecoder::POINTS;
        to.h = CrtDecoder::LINES;
        to.d = 1;
        SDL_UploadToGPUTexture(pass, &from, &to, true);
    }
    SDL_EndGPUCopyPass(pass);
    SDL_SubmitGPUCommandBuffer(commands);

    SDL_Texture* target = SDL_GetRenderTarget(renderer_);
    SDL_SetRenderTarget(renderer_, beam_);
    SDL_SetGPURenderState(renderer_, beam_state_);
    for (u32 i = 0; i < count; i++) {
        SDL_RenderTexture(renderer_, drive_[i], nullptr, nullptr);
    }

    const float pixels_per_triad = where.w / 256 / (float)tv_.triads_per_dot;
    const bool mask = pixels_per_triad >= MIN_PIXELS_PER_TRIAD;
    FaceUniforms face = {};
    for (u32 row = 0; row < 3; row++) {
        for (u32 column = 0; column < 3; column++) {
            face.to_srgb[row][column] = (float)crt::PHOSPHORS_TO_SRGB[tv_.matrix][row][column];
        }
    }
    face.spot_dark = (float)tv_.spot_dark;
    face.spot_white = (float)tv_.spot_white;
    face.pixel_lines = CrtDecoder::LINES / where.h;
    face.lines = CrtDecoder::LINES;
    face.screen_light = (float)crt::SCREEN_LIGHT;
    if (mask) {
        // the stripes' wave, averaged over a pixel's width, so that they don't beat with the pixels
        float pixel_angle = PI / pixels_per_triad;
        face.triads_per_pixel = 1 / pixels_per_triad;
        face.mask_swing = (float)tv_.mask_strength * std::sin(pixel_angle) / pixel_angle;
    }
    SDL_SetGPURenderStateFragmentUniforms(face_state_, 0, &face, sizeof(face));
    SDL_SetRenderTarget(renderer_, target);
    SDL_SetGPURenderState(renderer_, face_state_);
    SDL_RenderTexture(renderer_, beam_, nullptr, &where);
    SDL_SetGPURenderState(renderer_, nullptr);
}

} // namespace mite
