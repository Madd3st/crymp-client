-- Run CryMP's actual PS -> team scoring -> Award path with in-memory sync keys.
dofile("Pak/Scripts/WarsBots/PowerStruggle.lua")
local rules, entities, values, teams = {}, {}, {}, {}
InstantAction, TeamInstantAction, PowerStruggle = {}, {Server={}}, rules
g_gameRules = {class="PowerStruggle"}
local chunks={}
local function loadRules(name, first, after)
    local f=assert(io.open("Pak/CryMP/Scripts/GameRules/"..name..".lua","r"))
    local src=f:read("*a")
    f:close()
    local i=assert(src:find("function "..name..first,1,true))
    local j=assert(src:find("function "..name..after,i+1,true))
    chunks[#chunks+1]=src:sub(i,j-1)
end
loadRules("InstantAction",":ResetScore(",":ProcessScores(")
loadRules("TeamInstantAction",":ResetScore(",":ResetTeamScores(")
loadRules("TeamInstantAction",".Server:OnPlayerKilled(",":OnTeamKill(")
loadRules("TeamInstantAction",":CalculateScore(",".Server:OnTimer(")
loadRules("PowerStruggle",":ProcessScores(",":ProcessVehicleDeath(")
assert(loadstring(table.concat(chunks,"\n")))()
setmetatable(TeamInstantAction,{__index=InstantAction})
setmetatable(rules,{__index=TeamInstantAction})
System = {GetEntity=function(id) return entities[id] end}
CryAction = {SendGameplayEvent=function() end}
rules.SCORE_KILLS_KEY, rules.SCORE_DEATHS_KEY, rules.SCORE_HEADSHOTS_KEY = 100,101,102
rules.SCORE_TEAMKILLS_KEY, rules.SCORE_SELFKILLS_KEY = 105,106
rules.game = {
    GetTeamDefaultSpawnGroup=function() end,
    GetTeam=function(_,id) return teams[id] end,
    GetSynchedEntityValue=function(_,id,k) return values[id][k] end,
    SetSynchedEntityValue=function(_,id,k,v) values[id][k]=v end,
    KillPlayer=function() end
}
function rules:ResetReviveState() end
function rules:ResetPP() end
function rules:ResetCP() end
function rules:SetupPlayer() end
local points={0,0}
function rules:GetTeamScore(team) return points[team] end
function rules:SetTeamScore(team,score) points[team]=score end
function rules:GetState() return self.state end
function rules:IsHeadShot(hit) return hit.head end
local pp,cp,punish=0,0,0
function rules:AwardKillPP(hit) pp=pp+1 end
function rules:AwardKillCP(hit) cp=cp+1 end
function rules:OnTeamKill(target,shooter) assert(entities[shooter].actor:IsPlayer()); punish=punish+1 end
local function actor(id,team,human)
    teams[id],values[id]=team,{}
    entities[id]={id=id,actor={IsPlayer=function() return human end},GetWorldPos=function() end}
    rules:ResetScore(id)
    return entities[id]
end
local a,b,h=actor(1,1,false),actor(2,2,false),actor(3,2,true)
rules.state="InGame"
WarsBotsPS:Attach(rules)
WarsBotsPS:Attach(rules)
assert(WarsBotsPS:Register(1,1) and WarsBotsPS:Register(2,2))
local function check(who,k,d,hs,tk,sk)
    local v=values[who.id]
    assert(v[100]==k and v[101]==d and v[102]==hs and v[105]==(tk or 0) and v[106]==(sk or 0),
        string.format("id=%d got %d/%d/%d/%d/%d",who.id,v[100],v[101],v[102],v[105],v[106]))
end
local function kill(s,t,head)
    local beforePP,beforeCP=pp,cp
    TeamInstantAction.Server.OnPlayerKilled(rules,{target=t,targetId=t.id,shooter=s,shooterId=s and s.id,head=head})
    local award=s and (s.actor:IsPlayer() or rules.botPlayers[s.id]) and rules.state~="PostGame" and 1 or 0
    assert(pp==beforePP+award and cp==beforeCP+award,"PS currency calls")
end
kill(a,b,true); check(a,1,0,1); check(b,0,1,0)
kill(a,h,false); check(a,2,0,1); check(h,0,1,0)
kill(h,a,true); check(h,1,1,1); check(a,2,1,1)
kill(b,h,true); check(b,0,1,0,1); check(h,1,1,1); assert(punish==0)
kill(h,b,true); check(h,1,1,1,1); check(b,0,1,0,1); assert(punish==1)
kill(b,b,true); check(b,0,2,0,1,1)
kill(nil,a,false); check(a,2,2,1)
teams[2]=1
kill(a,b,true); check(a,2,2,1,1); check(b,0,2,0,1,1)
teams[2]=2
rules.state="PostGame"
kill(a,b,true); check(a,2,2,1,1); check(b,0,2,0,1,1)
rules.state="InGame"
rules:WarsBotsUnregister(1)
kill(a,b,true); check(a,2,2,1,1); check(b,0,3,0,1,1)
local old=a
a=actor(1,1,false)
values[1][100]=12; values[1][105]=3
assert(WarsBotsPS:Register(1,1))
check(a,0,0,0)
old.warsBot=true -- stale entity with the same id
kill(old,b,true); check(a,0,0,0)
kill(a,b,true); check(a,1,0,1); check(b,0,5,0,1,1)
assert(points[1]==3 and points[2]==1 and punish==1)
print("Power Struggle scores passed")
