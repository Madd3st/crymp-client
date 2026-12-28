#include "CryGame/Bots/BotHqProbe.h"
#include "CryGame/Bots/BotConfig.h"
#include <cassert>
#include <initializer_list>
using namespace WarsBots;
int main()
{
    assert(BotConfig::Get().qaHq == 0);
    assert(HqProbe::Ready(500,500,100,true,true));
    assert(!HqProbe::Ready(500,501,100,true,true));
    assert(!HqProbe::Ready(800,500,99.9f,true,true));
    assert(!HqProbe::Ready(800,500,100,false,true));
    assert(!HqProbe::Ready(800,500,100,true,false));
    float t, rise;
    assert(!HqProbe::Aim(52,0,t,rise));
    assert(!HqProbe::Aim(120,100,t,rise));
    for (float z : {-6.f,0.f,12.f})
    {
        assert(HqProbe::Aim(90,z,t,rise));
        const float h=z+rise;
        assert(std::fabs(std::sqrt(90*90+h*h)/40.f-t)<.001f);
        assert(std::fabs(h-4.9f*t*t-z)<.001f);
    }
}
