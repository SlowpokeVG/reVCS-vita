// The cheats from the pad's history (src/extras/CheatPresses.cpp): thumbs that type random codes at different speeds, a pad that is read 60 times a second, and ticks of
// the game of 16 to 70 ms. Every press has to arrive once and in order. The way of the game, one look for each tick, is run beside it to show what it loses.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/extras/CheatPresses.cpp"
static const char CODES[] = "TCXSUDLR12";
static unsigned short ButtonOf(char c) { for(auto &a : aCodes) if(a.code == c) return a.button; return 0; }
static int Random(int from, int to) { return from + rand() % (to - from + 1); }

int main()
{
	int wrong = 0, wrongGame = 0;
	const int ROUNDS = 2000, LENGTH = 24;
	for(int round = 0; round < ROUNDS; round++){
		srand(round + 1);
		// a press of 35 ms and more, the same button again after 35 ms and more, another one possibly before the first is let go
		char typed[LENGTH + 1]; int down[LENGTH], up[LENGTH]; int t = 400000;
		for(int i = 0; i < LENGTH; i++){
			typed[i] = CODES[rand() % 10];
			down[i] = t; up[i] = t + Random(35, 90) * 1000;
			for(int k = 0; k < i; k++) if(typed[k] == typed[i] && down[i] < up[k] + 35000){ down[i] = up[k] + 35000; up[i] = down[i] + Random(35, 90) * 1000; }
			t = down[i] + Random(18, 120) * 1000;
		}
		typed[LENGTH] = 0;
		cPadPresses presses; char got[256], game[256]; int n = 0, g = 0; unsigned short before = 0;
		static sPadSample ring[64]; int filled = 0; memset(ring, 0, sizeof(ring));
		int sampled = 0, tick = Random(0, 33) * 1000;
		for(; tick < t + 300000; tick += Random(16, 70) * 1000){
			for(; sampled <= tick; sampled += 16667){
				unsigned short b = 0;
				for(int i = 0; i < LENGTH; i++) if(sampled >= down[i] && sampled < up[i]) b |= ButtonOf(typed[i]);
				ring[filled++ % 64] = { 1000ull + sampled, b };
			}
			const int num = filled < 64 ? filled : 64;
			char codes[32]; const int c = presses.Read(ring, num, codes, 32);
			for(int i = 0; i < c && n < 255; i++) got[n++] = codes[i];
			const unsigned short now = ring[(filled - 1) % 64].buttons;
			for(const char *k = CODES; *k; k++) if(now & ~before & ButtonOf(*k) && g < 255) game[g++] = *k;
			before = now;
		}
		got[n] = game[g] = 0;
		if(strcmp(got, typed) != 0 && wrong++ < 3) printf("round %d: typed %s, got %s\n", round, typed, got);
		if(strcmp(game, typed) != 0) wrongGame++;
	}
	// what was pressed in the menu does not come afterwards; R with SELECT belongs to the trace; times that stand still are told
	cPadPresses p; char c[32]; sPadSample s[3] = { { 1000, 0 }, { 2000, 0 }, { 0, 0 } };
	bool good = p.Read(s, 2, c, 32) == 0;
	s[0] = { 500000, 0x40 }; s[1] = { 600000, 0 }; good = good && p.Read(s, 2, c, 32) == 0;
	s[0] = { 610000, 0x108 }; s[1] = { 620000, 0 }; good = good && p.Read(s, 2, c, 32) == 0;
	s[0] = { 640000, 8 }; s[1] = { 630000, 4 }; good = good && p.Read(s, 2, c, 32) == 2 && c[0] == '1' && c[1] == '2';
	int still = 0; for(int i = 0; i < 60; i++) if(p.Read(s, 2, c, 32) == -1) still++;
	good = good && still > 0;
	printf("cheat presses: %d of %d codes of %d presses wrong (one look for each tick: %d); rules %s\n", wrong, ROUNDS, LENGTH, wrongGame, good ? "ok" : "BROKEN");
	return wrong || !good;
}
