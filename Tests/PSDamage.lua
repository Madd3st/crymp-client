dofile("Pak/Scripts/WarsBots/PowerStruggle.lua")
local rules = {DamagePlayerToPlayer={}, GetDamageTable=function() return "native" end}
local function actor(id, human)
    return {id=id, actor={IsPlayer=function() return human end}}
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
function rules:ResetRevive() end
function rules:SetupPlayer(player) error("setup failed") end
assert(WarsBotsPS:Register(99,1)==false)
local ok,err=pcall(WarsBotsPS.Register,WarsBotsPS,2,1)
assert(not ok and string.find(err,"setup failed"))
assert(not WarsBotsPS:IsBot(2) and not a.warsBot)
function rules:SetupPlayer(player) assert(not player.warsBot) end
assert(not WarsBotsPS:Register(1,1) and not user.warsBot)
assert(WarsBotsPS:Register(2,1) and WarsBotsPS:IsBot(2) and a.warsBot)
rules:WarsBotsUnregister(2)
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
