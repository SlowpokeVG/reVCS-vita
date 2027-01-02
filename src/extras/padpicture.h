// PadPicture.cpp: the Vita in the menu "CONTROLS". Where the texts go: ControlPadMenuItem.cpp
#pragma once
namespace rw { struct Raster; }
rw::Raster *MakePadPicture();	// a texture. nil: no memory
enum { PADPICTURE_WIDTH = 256, PADPICTURE_HEIGHT = 128, PADPICTURE_LEFT = 14, PADPICTURE_TOP = 14 };	// units of the menu (480 x 272); left, top: the corner of the machine in the picture
#define PADPICTURE_PIXELS_PER_MM 2.505f		// the texture has two pixels to a unit: those of the 960 x 544 of the screen
#define PADPICTURE_MACHINE_WIDTH 182.0f		// from here on in millimetres
#define PADPICTURE_MACHINE_HEIGHT 83.5f
#define PADPICTURE_L_Y 5.0f
#define PADPICTURE_DPAD_Y 30.0f			// and of the four buttons
#define PADPICTURE_BUTTON_STEP 8.0f
#define PADPICTURE_SQUARE_Y 13.5f		// the line goes around Triangle
#define PADPICTURE_STICK_X 21.0f		// from the left or the right side
#define PADPICTURE_STICK_Y 51.0f
#define PADPICTURE_START_X 163.5f
#define PADPICTURE_START_Y 67.0f
#define PADPICTURE_SELECT_X 154.0f
#define PADPICTURE_SELECT_Y 75.5f
