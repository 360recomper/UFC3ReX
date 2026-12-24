#pragma once
#include <cstdint>
namespace fighter_memory {
void Prepare(uint8_t*, uint32_t);
void Game(uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t);
void Route(uint32_t, uint64_t&, uint64_t&, uint64_t&);
void ConfirmGame(uint8_t*);
void Graphics(uint8_t*, uint32_t);
void ConfirmGraphics(uint8_t*);
}
