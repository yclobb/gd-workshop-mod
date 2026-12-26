// The offline capture tool is not part of the public build; these keep the render paths that check for it compiling.
#include <Geode/Geode.hpp>
bool g_inDraw = false;
bool workshopRecActive() { return false; }
int workshopRecBeginFrame() { return 0; }
void workshopRecEndFrame() {}
void workshopRecCapture(GLuint, int, int) {}
