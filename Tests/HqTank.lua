-- Run the real PS purchase, production callback, damage observation and cleanup.
local function methods(file,first,last)
    local f=assert(io.open("Pak/CryMP/Scripts/GameRules/PowerStruggle"..file..".lua","r"))
    local s=f:read("*a")
    f:close()
    local i=assert(s:find(first,1,true))
    assert(loadstring(s:sub(i,assert(s:find(last,i+1,true))-1)))()
end
local r={Server={InGame={}},isServer=true,botPlayers={[7]=true},inBuyZone={[7]={}},lastHQHit={[2]=0}}
PowerStruggle=r
methods("Buying","local function restoreTankFactory","-- DS-049 PS-2")
methods("Buying","function PowerStruggle:GetProductionFactory(","function PowerStruggle:OnEnterBuyZone(")
methods("Buying","function PowerStruggle:IsInBuyZone(","function PowerStruggle:OnEnterServiceZone(")
methods("Alert","function PowerStruggle.Server:OnVehicleBuilt(","function PowerStruggle.Server:OnStartCapture(")

methods("","function PowerStruggle:SetUnclaimedVehicle(","function PowerStruggle:OnVehicleUnlocked(")
methods("","function PowerStruggle:AbandonPlayerVehicle(","function PowerStruggle:OnLeaveVehicleSeat(")
methods("","function PowerStruggle:CanEnterVehicle(","function PowerStruggle.Server:OnPlayerKilled(")
methods("","function PowerStruggle:RevivePlayer(channelId","function PowerStruggle:IsTeamLocked(")
methods("Buying","function PowerStruggle:EnoughPP(","function PowerStruggle:CheckBuyLimit(")
TeamInstantAction={RevivePlayer=function() return true end}
r.unclaimedVehicle={}
r.VEHICLE_CLAIM_TIME=90
local earned,limit=0,true
local flag,hp,power,pp,owner,queued,sent=0,5000,0,10,0,false,0
function r.Server.InGame:OnExplosion(hit)
    if hit.impact_targetId==9 then
        hp=math.max(0,hp-hit.damage)
        if not hit.silent then self.Server.OnHQHit(self,System.GetEntity(9),hit) end
    end
end
methods("Alert","local nativeExplosion=","-- Client Alerts")
local log={}
local client={Notice=function(self,channel) assert(channel==5) sent=sent+1 end}
local factory={id=8,onClient=client,CanBuild=function(_,name) return name=="ustactank" end,
    Capture=function(_,team) owner=team end,GetPowerLevel=function() return power end}
local entities={[7]={id=7,warsBot=true,actor={GetSpectatorMode=function() return 0 end,GetChannel=function() return 0 end,GetHealth=function() return 100 end}},
    [8]=factory,[9]={id=9,GetHealth=function() return hp end,GetWorldPos=function() return {x=0,y=0,z=0} end}}
NULL_ENTITY=0
_time=1
System={GetEntity=function(id) return entities[id] end,GetCVar=function(name)
    if name=="wb_qa_hq_tank" then return flag end
    assert(name=="wb_bot_ps_tactank")
    return earned
end,
    LogAlways=function(line) table.insert(log,line) end}
WarsBotsPSEvents=function() return false end
WarsBotsIsBot=function(_,id) return id==7 end
r.factories={factory}
r.game={GetTeam=function(_,id) return id==8 and owner or id==9 and 2 or 1 end,IsFrozen=function() return false end}
r.ppList={}
r.cpList={}
function r:GetState() return "InGame" end
function r:ItemExists() return true end
function r:IsVehicle() return true end
function r:GetPrice() return 750,10 end
function r:GetItemDef() return {vehicle=true,level=100} end
function r:GetTeamPower() return power end
function r:SetTeamPower(_,v) power=v end
function r:GetPlayerPP() return pp end
function r:AwardPPCount(_,v) pp=pp+v end
function r:CheckBuyLimit() return limit end
function r:AwardCPCount() end
function r.game:SetTeam(team,id) assert(team==1 and id==21) end
function factory:Buy(id)
    assert(id==7 and power==100 and owner==1 and not queued)
    self.onClient:Notice(0)
    self.onClient:Notice(5)
    queued=true
    return true
end
function factory:CancelJobForPlayer(id)
    if queued then
        self.onClient:Notice(0)
        queued=false
        r:OnPurchaseCancelled(id,1,"ustactank")
    end
end
local function buy() return r:WarsBotsTankBuy(7,8,9,flag) end
r.inBuyZone[7][8]=true
assert(buy()==0 and #log==0 and owner==0)
-- Reject any grant, including a no-op write. Only the native BuyVehicle
-- call may debit the buyer and the team.
local native,award,set=r.BuyVehicle,r.AwardPPCount,r.SetTeamPower
local paying,debits=false,0
function r:BuyVehicle(id,name)
    paying=true
    local ok=native(self,id,name)
    paying=false
    return ok
end
function r:AwardPPCount(id,v)
    assert(paying and id==7 and v==-750)
    debits=debits+1
    award(self,id,v)
end
function r:SetTeamPower(team,v)
    assert(paying and team==1 and v==power-10)
    debits=debits+1
    set(self,team,v)
end
earned=1
assert(buy()==0 and owner==0)
owner=1
pp=750
power=99
assert(not r:GetProductionFactoryId(7,"ustactank",false) and buy()==0)
factory.GetPowerLevel=function() return 100 end
power=9
assert(buy()==0)
power=100
assert(r:GetProductionFactoryId(7,"ustactank",false)==8)
pp=749
assert(buy()==0)
pp=750
limit=false
assert(buy()==0)
limit=true
r.inBuyZone[7][8]=nil
assert(buy()==0 and debits==0 and not queued)
r.inBuyZone[7][8]=true
assert(r:WarsBotsTankBuy(7,8,9,1)==0)
for i=1,8 do
    pp,power=780,100
    assert(buy()==1 and queued and pp==30 and power==90 and debits==2*i)
    assert(buy()==0 and #log==0)
    queued=false
    r.Server.OnVehicleBuilt(r,factory,"ustactank",20+i,7,1,1)
    assert(r:WarsBotsTankBuilt(7,1)==20+i)
    if i==1 then
        local lock=7
        local tank={id=21,vehicle={GetOwnerId=function() return lock end,
            SetOwnerId=function(_,id) lock=id end,GetMovementType=function() return "land" end,
            KillAbandonTimer=function() end}}
        r:VehicleOwnerDeath(entities[7])
        r:UpdateUnclaimedVehicles(10)
        assert(r:RevivePlayer(0,entities[7]) and r:CanEnterVehicle(tank,7))
        assert(lock==7 and r.unclaimedVehicle[21].time==80 and r:WarsBotsTankBuilt(7,1)==21)
        r:OnEnterVehicleSeat(tank,{},7)
        assert(lock==NULL_ENTITY and not r.unclaimedVehicle[21])
    end
    r:WarsBotsTankEnd(7,1)
end
assert(r.wbTanks[1].attempt==0 and factory.onClient==client)
r.BuyVehicle,r.AwardPPCount,r.SetTeamPower=native,award,set
owner,pp,power,sent=0,10,0,0
flag=1 -- both enabled: only the local probe may buy
assert(r:WarsBotsTankBuy(7,8,9,0)==0)
r.inBuyZone[7][8]=nil
assert(buy()==0 and #log==0)
r.inBuyZone[7][8]=true
assert(buy()==1 and pp==0 and power==90 and queued and sent==1)
assert(buy()==0 and r:WarsBotsTankBuilt(7,1)==0)
r:WarsBotsTankEnd(7,1)
assert(not queued and pp==750 and power==100 and factory.onClient==client)
for _=2,6 do assert(buy()==1); r:WarsBotsTankEnd(7,1); end
assert(buy()==0 and not queued and factory.onClient==client)
r:WarsBotsTankReset()
assert(buy()==1)
r.Server.OnVehicleBuilt(r,factory,"ustactank",12,99,1,1)
assert(r:WarsBotsTankBuilt(7,1)==0)
queued=false
r.Server.OnVehicleBuilt(r,factory,"ustactank",13,7,1,1)
assert(r:WarsBotsTankBuilt(7,1)==13 and factory.onClient==client)
local count=#log
r:WarsBotsTankShot(7,1,19)
r.Server.InGame.OnExplosion(r,{type="tac",shooterId=7,weaponId=19,damage=0,impact_targetId=9})
assert(#log==count)
r:WarsBotsTankShot(7,1,20)
r.Server.InGame.OnExplosion(r,{type="tac",shooterId=7,weaponId=20,damage=1,impact_targetId=9,silent=true})
assert(#log==count)
hp=5000
for i=1,3 do
    local before=hp
    r:WarsBotsTankShot(7,1,20+i)
    local hit={type="tac",shooterId=7,weaponId=77,damage=2000,impact_targetId=8}
    local n=#log
    r.Server.InGame.OnExplosion(r,hit)
    assert(#log==n)
    hit.weaponId=20+i
    hit.impact_targetId=9
    r.Server.InGame.OnExplosion(r,hit)
    assert(#log==n+1 and log[#log]:find("hp_before="..before.." hp_after="..hp,1,true))
end
local n=#log
r.Server.InGame.OnExplosion(r,{type="tac",shooterId=7,weaponId=55,damage=0,impact_targetId=3,pos={x=3,y=4,z=0}})
assert(#log==n+1 and log[#log]:find("burst",1,true) and log[#log]:find("hq_distance=5.0 direct=false",1,true))
r:WarsBotsTankReset()
assert(not r.wbTanks)
print("HQ tank rules PASS")
