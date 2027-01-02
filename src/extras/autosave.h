// AutoSave.cpp: the game saves by itself after each mission that was passed
#pragma once
enum { CARD_MEMORY = 100 };	// as a file of the card: what is written goes into memory (CardCatch in CardFiles.cpp)
void AutoSaveMissionPassed();	// REGISTER_MISSION_PASSED
void AutoSaveNotNeeded();	// the player has saved
void DrawAutoSaveDisk();	// in the HUD
void ProcessAutoSave();		// in every tick of the game, after CGameLogic::Update
