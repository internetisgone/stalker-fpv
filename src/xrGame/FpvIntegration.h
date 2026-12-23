#pragma once

class CActor;
class CLevel;

namespace FpvIntegration
{
bool Active();
bool OnKey(CLevel& level, int key, bool pressed);
void UpdateCamera(CActor& actor);
void Stop();
}
