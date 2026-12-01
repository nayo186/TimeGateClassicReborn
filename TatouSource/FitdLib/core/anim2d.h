///////////////////////////////////////////////////////////////////////////////
// Alone In The Dark Re-Haunted
// Copyright (C) 2026 Infogrames / Spacefarer Retro Remasters LLC
// Based on FITD by yaz0r, Re-haunted is released under GPL
// Author: Jake Jackson (jake@spacefarergames.com)
//
// 2D animation declarations
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "hybrid.h"

struct sAnim2d {
    uint16_t frame;
    uint32_t time;
    uint16_t flagEndInterAnim;
    std::vector<sHybrid_Anim>::iterator pAnim;
    sHybrid_Animation* pAnimation;
    int16_t ScreenXMin;
    int16_t ScreenYMin;
    int16_t ScreenXMax;
    int16_t ScreenYMax;
};

extern std::array<sAnim2d, 20> TabAnim2d;
extern int NbAnim2D;
extern sHybrid* PtrAnim2D;

// Time Gate's Windows edition shown at 640 x 400: each camera's animations
// drawn for that size (CAMERXnn.PAK), each with its own frames and times, as
// its 640 program plays them (BUGS.md G80)
struct sAnim2d640 {
    sHybrid_Animation* pAnimation = nullptr;   // nullptr: drawn at 320 x 200
    int frame = 0;
    uint32_t time = 0;
};
extern std::array<sAnim2d640, 20> TabAnim2d640;
extern sHybrid* PtrAnim2D640;

// Stops every 2D animation
void resetAnim2D();
// Loads the 2D animations of a camera (ANIMnn.PAK)
void load2dAnims(int cameraIdx);
// Starts a 2D animation
void startAnim2d(int index);
// Advances and draws the 2D animations
void handleAnim2d();
// Advances the 2D animation of the current object (AF_OBJ_2D); a one-shot
// one ends with no animation (-1), what scripts wait for
void animObjet2d();