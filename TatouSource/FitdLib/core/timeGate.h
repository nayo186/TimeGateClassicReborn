#pragma once

// Time Gate's start: its menu of coins, then the game
void startTimeGate();
// Esc during Time Gate's game: its menu of coins (load, save, new game,
// quit); Esc again goes back to the game
void timeGatePauseMenu();
// Time Gate's inventory: the stained glass, the object in 3D, its actions
void timeGateInventory();
// The game is over: its music, sounds and voice stop (BUGS.md G91, G93)
void timeGateEndGameSounds();
