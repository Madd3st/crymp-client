dofile("Pak/Scripts/WarsBots/PowerStruggle.lua")
local rules = {DamagePlayerToPlayer={}, GetDamageTable=function() return "native" end}
local function actor(id, human)
    return {id=id, actor={IsPlayer=function() return human end, GetChannel=function() return 0 end}}
end
local user, a, b, npc = actor(1,true), actor(2,false), actor(3,false), actor(4,false)
WarsBotsPS:Attach(rules)
local hook=rules.GetDamageTable
WarsBotsPS:Attach(rules)
assert(hook==rules.GetDamageTable)
local entities = {user,a,b,npc}
System = {GetEntity=function(id) return entities[id] end}
rules.game = {GetTeamDefaultSpawnGroup=function(_, team) assert(team==1) end}
local resets=0
function rules:ResetScore(id) resets=resets+1 end
function rules:ResetPP() end
function rules:ResetCP() end
-- Exercise the production RMI guard and queue reset, including their registration order.
local function loadRules(file, first, after)
    local f=assert(io.open("Pak/CryMP/Scripts/GameRules/"..file..".lua","r"))
    local source=f:read("*a")
    f:close()
    local i=assert(string.find(source,first,1,true))
    local j=assert(string.find(source,after,i+1,true))
    assert(loadstring(string.sub(source,i,j-1)))()
end
PowerStruggle=rules
loadRules("InstantAction","function WarsBotsIsBot(","-- WarsBots DS-052")
loadRules("PowerStruggle","function PowerStruggle:ResetRevive","function PowerStruggle:IsInReviveQueue(")
local calls=0
rules.onClient={ClReviveCycle=function(_,channel,active)
    assert(channel==0 and active==false)
    calls=calls+1
end}
rules.reviveQueue={}
rules:ResetRevive(1)
assert(calls==1 and rules.reviveQueue[1].active==false) -- listen host
rules:ResetRevive(1,true)
assert(calls==2 and not rules.reviveQueue[1])
function rules:SetupPlayer(player) error("setup failed") end
assert(WarsBotsPS:Register(99,1)==false)
local ok,err=pcall(WarsBotsPS.Register,WarsBotsPS,2,1)
assert(not ok and string.find(err,"setup failed"))
assert(not WarsBotsPS:IsBot(2) and not a.warsBot)
assert(calls==2, "failed bot setup sent ClReviveCycle")
assert(not rules.reviveQueue[2])
function rules:SetupPlayer(player) assert(not player.warsBot) end
assert(not WarsBotsPS:Register(1,1) and not user.warsBot)
assert(WarsBotsPS:Register(2,1) and WarsBotsPS:IsBot(2) and a.warsBot)
rules:WarsBotsUnregister(2)
assert(not rules.reviveQueue[2])
rules:WarsBotsUnregister(2)
assert(not WarsBotsPS:IsBot(2) and not a.warsBot)
assert(WarsBotsPS:Register(2,1))
entities[2]=nil
rules:WarsBotsUnregister(2)
assert(not WarsBotsPS:IsBot(2))
a=actor(2,false)
entities[2]=a
assert(WarsBotsPS:Register(2,1) and WarsBotsPS:Register(3,1))
assert(resets==5)
assert(calls==2 and rules.reviveQueue[2].active==false and rules.reviveQueue[3].active==false)
rules:ResetRevive(2)
assert(calls==2)
rules:ResetRevive(1)
assert(calls==3)
npc.warsBot=true
for _,pair in ipairs({{user,a},{a,user},{a,b},{a,a}}) do
    assert(rules:GetDamageTable(pair[1],pair[2])==rules.DamagePlayerToPlayer)
end
for _,pair in ipairs({{user,user},{npc,user},{a,npc},{npc,b},{a,{}}}) do
    assert(rules:GetDamageTable(pair[1],pair[2])=="native")
end
assert(rules:GetDamageTable(nil,a)=="native")
a.warsBot=nil
assert(rules:GetDamageTable(user,a)=="native")
print("PS damage routing passed")
