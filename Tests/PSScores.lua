-- Run the actual PS -> team rules -> Award path against in-memory synced values.
-- TeamInstantAction ships only in GameData/ZPatch1, so CI models its player-only
-- boundary. Pass a local file containing the stock ProcessScores for parity.
dofile("Pak/Scripts/WarsBots/PowerStruggle.lua")
local rules, entities, values, teams = {}, {}, {}, {}
InstantAction, PowerStruggle, TeamInstantAction = rules, rules, {}
local function loadRules(name, first, after)
    local f=assert(io.open("Pak/CryMP/Scripts/GameRules/"..name..".lua","r"))
    local src=f:read("*a")
    f:close()
    local i=assert(src:find("function "..name..":"..first.."(",1,true))
    local j=assert(src:find("function "..name..":"..after.."(",i+1,true))
    assert(loadstring(src:sub(i,j-1)))()
end
loadRules("InstantAction","ResetScore","ProcessScores")
loadRules("PowerStruggle","ProcessScores","ProcessVehicleDeath")
if arg[1] then
    dofile(arg[1])
else
    function TeamInstantAction:ProcessScores(hit, tk)
        if self:GetState()=="PostGame" then return end
        local t, s = hit.target, hit.shooter
        if t.actor:IsPlayer() then self:Award(t,1,0,0) end
        if s and s.actor:IsPlayer() then
            local penalty = tk or s==t
            self:Award(s,0,penalty and -1 or 1,not penalty and self:IsHeadShot(hit) and 1 or 0)
        end
    end
end
System = {GetEntity=function(id) return entities[id] end}
CryAction = {SendGameplayEvent=function() end}
rules.SCORE_KILLS_KEY, rules.SCORE_DEATHS_KEY, rules.SCORE_HEADSHOTS_KEY = 100,101,102
rules.game = {
    GetTeamDefaultSpawnGroup=function() end,
    GetTeam=function(_,id) return teams[id] end,
    GetSynchedEntityValue=function(_,id,k) return values[id][k] end,
    SetSynchedEntityValue=function(_,id,k,v) values[id][k]=v end
}
function rules:ResetReviveState() end
function rules:ResetPP() end
function rules:ResetCP() end
function rules:SetupPlayer() end
function rules:GetTeamScore() return 0 end
function rules:SetTeamScore() end
function rules:GetState() return self.state end
function rules:IsHeadShot(hit) return hit.head end
local pp,cp=0,0
function rules:AwardKillPP(hit) pp=pp+1 end
function rules:AwardKillCP(hit) cp=cp+1 end
local function actor(id,team,human)
    teams[id],values[id]=team,{}
    entities[id]={id=id,actor={IsPlayer=function() return human end}}
    rules:ResetScore(id)
    return entities[id]
end
local a,b,h=actor(1,1,false),actor(2,2,false),actor(3,2,true)
rules.state="InGame"
WarsBotsPS:Attach(rules)
WarsBotsPS:Attach(rules)
assert(WarsBotsPS:Register(1,1) and WarsBotsPS:Register(2,2))
local function check(who,k,d,hs)
    local v=values[who.id]
    assert(v[100]==k and v[101]==d and v[102]==hs,
        string.format("id=%d got %d/%d/%d expected %d/%d/%d",who.id,v[100],v[101],v[102],k,d,hs))
end
local function kill(s,t,head,tk)
    local beforePP,beforeCP=pp,cp
    rules:ProcessScores({target=t,shooter=s,head=head},tk)
    local award=s and (s.actor:IsPlayer() or rules.botPlayers[s.id]) and rules.state~="PostGame" and 1 or 0
    assert(pp==beforePP+award and cp==beforeCP+award,"PS currency calls")
end
kill(a,b,true,false); check(a,1,0,1); check(b,0,1,0)
kill(a,h,false,false); check(a,2,0,1); check(h,0,1,0)
kill(h,a,true,false); check(h,1,1,1); check(a,2,1,1)
kill(b,h,true,false); check(b,-1,1,0); check(h,1,2,1) -- stock leaves tk false for bots
kill(h,b,true,true); check(h,0,2,1); check(b,-1,2,0)
kill(b,b,true,false); check(b,-2,3,0)
kill(nil,a,false,false); check(a,2,2,1)
kill(a,b,true,true); check(a,1,2,1)
rules.state="PostGame"
kill(a,b,true,false); check(a,1,2,1); check(b,-2,4,0)
rules.state="InGame"
rules:WarsBotsUnregister(1)
kill(a,b,true,false); check(a,1,2,1); check(b,-2,5,0)
local old=a
a=actor(1,1,false)
assert(WarsBotsPS:Register(1,1))
check(a,0,0,0)
old.warsBot=true -- stale entity with the same id
kill(old,b,true,false); check(a,0,0,0)
kill(a,b,true,false); check(a,1,0,1); check(b,-2,7,0)
print("Power Struggle scores passed")
