"""Compile the production Register caller with script/engine boundaries stubbed."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
src = (root / "Code/CryGame/Bots/BotMatch.cpp").read_text(encoding="utf-8-sig")
register = src[src.index("bool BotMatch::Register("):src.index("void BotMatch::EquipLikePlayer(")]
final_scores = src[src.index("void BotMatch::LogFinalScores("):src.index("void BotMatch::LogScores(")]
stub = r"""
#include <cassert>
#include <cstring>
#include <vector>
using EntityId=unsigned;
int rows=0;
#define WB_LOG(...) ((void)0)
using ScriptHandle = unsigned;
using TSynchedKey = int;
bool ps=true, invoked=true, accepted=false, score=true, participant=false;
int resets=0;
struct IScriptTable {
    void GetValue(const char* key,bool& out) { out=std::strcmp(key,"USE_SPAWN_GROUPS")!=0; }
    bool GetValue(const char*,int&) {return false;}
    void SetValue(const char* key,bool v) {assert(!std::strcmp(key,"warsBotParticipant")); participant=v;}
} table;
struct SmartScriptTable {
    IScriptTable* ptr=nullptr;
    IScriptTable* GetPtr(){return ptr;}
};
struct System {
    bool ExecuteFile(const char*){return true;}
    bool GetGlobalValue(const char*,SmartScriptTable& t){t.ptr=&table;return true;}
    bool BeginCall(IScriptTable* t,const char* key){return t==&table && !std::strcmp(key,"Register");}
    void PushFuncParam(IScriptTable* t){assert(t==&table);}
    void PushFuncParam(unsigned id){assert(id==7);}
    void PushFuncParam(int team){assert(team==2);}
    bool EndCall(bool& out){out=accepted;return invoked;}
} script;
struct Env {bool bServer=true; System* pScriptSystem=&script;} env, *gEnv=&env;
namespace Script {
template<typename... T> bool CallMethod(IScriptTable*,const char* key,T...){
    if (!std::strcmp(key,"ResetScore")) {++resets;return score;}
    return invoked; // no Lua result requested
}
}
struct IActor {
    IActor* GetEntity(){return this;}
    unsigned GetEntityId(){return 7;}
    IScriptTable* GetScriptTable(){return &table;}
};
struct CGameRules : IActor {
    int GetTeam(unsigned){return 2;}
    void SetSynchedEntityValue(unsigned,int,int){}
    void GetSynchedEntityValue(unsigned id,int key,int& out){out=int(id)*1000+key;}
};
struct BotGameModePolicy {bool attachParticipant; BotGameModePolicy Policy(){return *this;}};
namespace BotMatch {
bool IsBot(CGameRules&,unsigned){return true;}
BotGameModePolicy Mode(CGameRules&){return {ps};}
bool Register(CGameRules&,IActor&);
bool IsPowerStruggle(CGameRules&){return ps;}
void Collect(CGameRules&,std::vector<unsigned>& ids){ids={7,19};}
void LogFinalScores(CGameRules&);
}
"""
capture = r"""
#undef WB_LOG
void row(int,const char*,unsigned id,int k,int d,int h,int team,int self){
    assert(id==(rows==0?7:19));
    int base=int(id)*1000;
    assert(k==base+100 && d==base+101 && h==base+102 && team==base+105 && self==base+106);
    ++rows;
}
#define WB_LOG row
"""
cases = r"""
int main(){
    CGameRules rules; IActor actor;
    ps=false; BotMatch::LogFinalScores(rules); assert(!rows);
    ps=true; BotMatch::LogFinalScores(rules); assert(rows==2);
    assert(!BotMatch::Register(rules,actor) && !participant); // Lua false
    accepted=true; invoked=false;
    assert(!BotMatch::Register(rules,actor) && !participant); // script error
    invoked=true;
    assert(BotMatch::Register(rules,actor) && participant && resets==0);
    ps=false; participant=false; score=false;
    assert(!BotMatch::Register(rules,actor) && !participant);
    score=true;
    assert(BotMatch::Register(rules,actor) && participant && resets==2);
}
"""
path = root / "units/registration.cpp"
path.write_text(stub + register + capture + final_scores + cases, encoding="utf-8")
subprocess.run(["cl.exe", "/nologo", "/std:c++17", "/EHsc", path.name], cwd=path.parent, check=True)
subprocess.run([str(path.with_suffix(".exe"))], cwd=path.parent, check=True)
print("BotMatch registration caller passed")
