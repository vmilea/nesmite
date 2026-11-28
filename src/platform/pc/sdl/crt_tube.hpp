#pragma once

#include <base/common.hpp>
#include <platform/pc/sdl/crt_figures.hpp>
#include <SDL3/SDL.h>

namespace mite {

// A CRT's tube on the GPU: takes what CrtDecoder sends the cathodes, and draws the light that lands on
// each screen pixel, in linear light throughout.
class CrtTube final
{
public:
    // False if the renderer can't take our shaders: then there's no CRT picture
    bool create(SDL_Renderer* renderer);
    void destroy();

    void set_tv(const crt::Tv& tv);

    static constexpr u32 MAX_FRAMES = 3;

    // Draws a picture on the render target, from 1 frame of points, or from up to MAX_FRAMES whose light
    // it averages
    void draw(const u32* const* frames, u32 count, const SDL_FRect& where);

private:
    SDL_Renderer* renderer_ = nullptr;
    SDL_GPUShader* beam_shader_ = nullptr;
    SDL_GPUShader* face_shader_ = nullptr;
    SDL_GPURenderState* beam_state_ = nullptr;
    SDL_GPURenderState* face_state_ = nullptr;
    SDL_Texture* drive_[MAX_FRAMES] = {};
    SDL_GPUTransferBuffer* upload_ = nullptr; // the frames' points, on their way to drive_
    SDL_Texture* beam_ = nullptr; // the light along each line
    crt::Tv tv_ = {};
};

} // namespace mite
