"""Exercise the PS driver recovery with the production body and fake engine interfaces."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root / "Code/CryGame/Bots/BotInstance.cpp").read_text(encoding="utf-8-sig")
method = src[src.index("static void RestoreDriverBody("):src.index("void BotInstance::Update(")]
mock = r"""
#include <cassert>
#define WB_LOG(...) ((void)0)
using EntityId=unsigned;
enum { PE_LIVING=2, eColliderMode_Undefined=0, eColliderMode_Disabled=1, eColliderModeLayer_Game=1 };
bool is_unused(int x){return x==-1;}
struct pe_player_dynamics { int bActive=-1; };
enum { pef_disabled=32 };
struct pe_params_flags { unsigned flags=0; };
struct IPhysicalEntity {
    unsigned flags=0;
    int GetParams(pe_params_flags* d){d->flags=flags;return 1;}
    int active=1, type=PE_LIVING;
    int GetType(){return type;}
    int GetParams(pe_player_dynamics* d){d->bActive=active;return 1;}
};
struct IEntity {
    bool hidden=false, invisible=false;
    int changes=0;
    bool IsHidden(){return hidden;}
    bool IsInvisible(){return invisible;}
    void Hide(bool v){assert(hidden && !v);hidden=v;++changes;}
    void Invisible(bool v){assert(invisible && !v);invisible=v;++changes;}
    void EnablePhysics(bool v){assert(v && (body.flags & pef_disabled));body.flags &= ~pef_disabled;++changes;}
    unsigned id=4;
    IEntity* parent=nullptr;
    IPhysicalEntity body;
    IPhysicalEntity* GetPhysics(){return &body;}
    unsigned GetId(){return id;}
    IEntity* GetParent(){return parent;}
};
struct CActor {
    IEntity entity;
    bool linked=false, spectator=false;
    int mode=3, health=100, refreshes=0, releases=0, detach=0;
    int GetHealth(){return health;}
    bool GetLinkedVehicle(){return linked;}
    bool GetSpectatorMode(){return spectator;}
    IEntity* GetEntity(){return &entity;}
    CActor* GetAnimatedCharacter(){return this;}
    int GetPhysicalColliderMode(){return mode;}
    void LinkToVehicle(unsigned id){assert(!id);++detach;}
    void ForceRefreshPhysicalColliderMode(){++refreshes;}
    void RequestPhysicalColliderMode(int m,int layer,const char*){
        assert(m==eColliderMode_Undefined && layer==eColliderModeLayer_Game && refreshes==1);++releases;
    }
};
"""
test = r"""
int main() {
    CActor a;
    RestoreDriverBody(a,44); assert(!a.releases && !a.detach);
    assert(a.entity.changes==0);
    a.entity.hidden=true;
    a.mode=1;
    RestoreDriverBody(a,0);
    a.linked=true; RestoreDriverBody(a,44); a.linked=false;
    a.health=0; RestoreDriverBody(a,44); a.health=100;
    a.spectator=true; RestoreDriverBody(a,44); a.spectator=false;
    a.entity.body.type=9; RestoreDriverBody(a,44); a.entity.body.type=PE_LIVING;
    assert(!a.releases && !a.detach);
    assert(a.entity.hidden && !a.entity.changes);
    RestoreDriverBody(a,44); assert(a.releases==1 && !a.detach && !a.entity.hidden);
    CActor tank;
    tank.entity.hidden=true;
    RestoreDriverBody(tank,44);
    assert(!tank.entity.hidden && tank.entity.changes==1 && !tank.releases);
    RestoreDriverBody(tank,44); assert(tank.entity.changes==1);
    tank.entity.invisible=true; tank.entity.body.flags=pef_disabled | 2;
    RestoreDriverBody(tank,44);
    assert(!tank.entity.invisible && tank.entity.body.flags==2 && tank.entity.changes==3);
    CActor b;
    b.entity.body.active=0; RestoreDriverBody(b,44); assert(b.releases==1);
    CActor c; IEntity other;
    c.entity.parent=&other; c.entity.hidden=true;
    RestoreDriverBody(c,44); assert(!c.detach && !c.releases);
    other.id=44; RestoreDriverBody(c,44); assert(c.detach==1 && !c.releases && c.entity.hidden);
}
"""
out = root / "units"
out.mkdir(exist_ok=True)
cpp = out / "DriverRevive.cpp"
cpp.write_text(mock + method + test, encoding="utf-8")
subprocess.run(["cl.exe", "/nologo", "/std:c++17", "/EHsc", cpp.name], cwd=out, check=True)
subprocess.run([str(cpp.with_suffix(".exe"))], cwd=out, check=True)
print("PS vehicle revive passed")
