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
rules.botPlayers[2], rules.botPlayers[3] = true, true
a.warsBot, b.warsBot, npc.warsBot = true, true, true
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
