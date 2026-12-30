-- WarsBots: PowerStruggle integration for a channel-0 bot. Native channels and Actor:IsPlayer stay unchanged.
-- Attach once per rules object; Register is called by BotMatch after SetTeam, before the bot's first revive.
WarsBotsPS = WarsBotsPS or {};

function WarsBotsPS:Attach(rules)
    if rules.warsBotsPSAttached then return; end
    self.rules = rules;
    rules.botPlayers = rules.botPlayers or {};
    local function registered(entity)
        return entity.warsBot == true and rules.botPlayers[entity.id] == true;
    end
    local function scoringBot(entity)
        return entity and entity.actor and registered(entity) and not entity.actor:IsPlayer()
            and System.GetEntity(entity.id) == entity;
    end

    local originalScores = rules.ProcessScores;
    if originalScores then
        rules.ProcessScores = function(self, hit, tk)
            local target, shooter = hit.target, hit.shooter;
            local victim = scoringBot(target);
            local killer = scoringBot(shooter);
            if not victim and not killer then return originalScores(self, hit, tk); end
            if self:GetState() == "PostGame" then return; end

            -- Keep human scores and all PP/CP in the original PS handler.
            local deaths = victim and self:GetPlayerDeaths(target.id);
            local kills = killer and self:GetPlayerScore(shooter.id);
            originalScores(self, hit, tk);
            if victim and self:GetPlayerDeaths(target.id) == deaths then
                self:Award(target, 1, 0, 0);
            end
            if killer and self:GetPlayerScore(shooter.id) == kills then
                -- TeamInstantAction computes tk only for player shooters.
                local team = self.game:GetTeam(shooter.id);
                if shooter == target or tk or (team ~= 0 and team == self.game:GetTeam(target.id)) then
                    self:Award(shooter, 0, -1, 0);
                else
                    self:Award(shooter, 0, 1, self:IsHeadShot(hit) and 1 or 0);
                end
            end
        end
    end

    -- Only match participants use PvP scaling. Keep native NPC and world damage.
    local original = rules.GetDamageTable;
    if original then
        rules.GetDamageTable = function(self, source, target)
            if self == rules and self.DamagePlayerToPlayer and source and source.actor and target and target.actor then
                local s, t = registered(source), registered(target);
                if (s and (t or target.actor:IsPlayer())) or (t and source.actor:IsPlayer()) then
                    return self.DamagePlayerToPlayer;
                end
            end
            return original(self, source, target);
        end
    end
    function rules:WarsBotsUnregister(id)
        if not self.botPlayers[id] then return; end
        self.botPlayers[id] = nil;
        if self.reviveQueue then self:ResetReviveState(id, true); end
        local player = System.GetEntity(id);
        if player and player.actor and not player.actor:IsPlayer() then player.warsBot = nil; end
    end
    rules.warsBotsPSAttached = true;
end

function WarsBotsPS:Register(playerId, teamId)
    local rules = self.rules;
    if not rules then return false; end
    local player = System.GetEntity(playerId);
    if not player or not player.actor or player.actor:IsPlayer() then return false; end
    if type(rules.ResetScore) ~= "function" or type(rules.ResetReviveState) ~= "function" then return false; end
    rules:ResetScore(playerId);

    -- PP/CP/score/revive bookkeeping normally done by PowerStruggle.Server:OnClientConnect. Some of these live in the
    -- stock game scripts, not in our pak: call what exists and log what does not (a missing one must not abort).
    for _, fn in ipairs({"ResetPP", "ResetCP"}) do
        if type(rules[fn]) == "function" then rules[fn](rules, playerId);
        else Log("WarsBots PS Register: rules:%s missing", fn); end
    end
    -- C-134: a player gets ppList.START in PowerStruggle.Server:OnClientEnteredGame(reset); a bot never goes through it,
    -- so ResetPP above left it at 0 and every first-life purchase failed ('PS BUY skip pp=0', C-126).
    if type(rules.SetPlayerPP) == "function" and rules.ppList and rules.ppList.START then
        rules:SetPlayerPP(playerId, rules.ppList.START);
    end
    if type(rules.SetupPlayer) == "function" then rules:SetupPlayer(player);
    else Log("WarsBots PS Register: rules:SetupPlayer missing"); end

    -- Keep the team set by BotInstance::Spawn; the spawn group is what PS RevivePlayer needs with USE_SPAWN_GROUPS.
    local group = rules.game:GetTeamDefaultSpawnGroup(teamId);
    if group and group ~= NULL_ENTITY then
        player.spawnGroupId = group;
        rules:SetPlayerSpawnGroup(playerId, group);
    end
    -- Publish only once all potentially failing setup calls have finished.
    if System.GetEntity(playerId) ~= player then return false; end
    -- ResetRevive also notifies a client. There is no client for this pending bot.
    rules:ResetReviveState(playerId);
    rules.botPlayers[playerId] = true;
    player.warsBot = true;
    return true;
end

function WarsBotsPS:IsBot(playerId)
    return self.rules and self.rules.botPlayers and self.rules.botPlayers[playerId] == true;
end
