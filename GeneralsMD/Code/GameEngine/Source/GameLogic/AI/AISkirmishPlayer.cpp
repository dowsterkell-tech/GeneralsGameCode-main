///////////////////////////////////////////////////////////////////////////////////////////////////
// TRAINING BOT BOOST V2 (Smart Adaptive AI) //////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
static Bool s_botConfigLoaded = false;
static Int  s_botStartBonus = 25;          // $ per second right after the warm-up ends
static Int  s_botMaxBonus = 65;            // $ per second once the ramp has finished
static Int  s_botWarmupSeconds = 45;       // no bonus before this many seconds of game time
static Int  s_botRampSeconds = 360;        // seconds to go from StartBonus up to MaxBonus
static Int  s_botOnlyBrutal = 1;           // 1 = only Brutal AI gets the bonus, 0 = every skirmish AI
static Int  s_botAttackStartSeconds = 110; // the attack controller starts after this many seconds
static Int  s_botAttackMinUnits = 8;       // base wave power needed
static Int  s_botAttackCheckSeconds = 10;  // how often the attack controller looks at the army
static Int  s_botWaveGrowSeconds = 45;     // wave grows by 1 every this many seconds (0 = never)
static Int  s_botMaxWaveUnits = 18;        // max base wave size (before learned bonus)
static Int  s_botJudgeSeconds = 75;        // how long after a wave leaves the bot judges how it went

static void botLog( const char *text )
{
	FILE *f = fopen("AIBoostLog.txt", "a");
	if (f != nullptr) {
		fprintf(f, "%s\n", text);
		fclose(f);
	}
}

// ---- THE BRAIN ----
static Int  s_brainWaveBonus = 0;
static Int  s_brainWaves = 0;
static Bool s_brainLoaded = false;

#define BOT_MAX_PLAYERS 16
#define BOT_MAX_TRACKED 64
static ObjectID     s_waveIds[BOT_MAX_PLAYERS][BOT_MAX_TRACKED];
static Int          s_waveCount[BOT_MAX_PLAYERS];
static UnsignedInt  s_waveJudgeFrame[BOT_MAX_PLAYERS];
static Int          s_lastAttackSeconds[BOT_MAX_PLAYERS]; // tracks when the bot last attacked
static UnsignedInt  s_botLastFrame = 0;

static void clampBrain()
{
	// Keep learned bonus realistic so the bot never paralyzes itself
	if (s_brainWaveBonus < -3)	s_brainWaveBonus = -3;
	if (s_brainWaveBonus > 6)	s_brainWaveBonus = 6;
	if (s_brainWaves < 0)		s_brainWaves = 0;
}

static void loadBrain()
{
	if (s_brainLoaded) {
		return;
	}
	s_brainLoaded = true;

	FILE *f = fopen("AIBoostBrain.txt", "r");
	if (f == nullptr) {
		botLog("brain file not found - starting fresh (V2)");
		return;
	}
	char line[64];
	while (fgets(line, sizeof(line), f)) {
		char key[32];
		int value = 0;
		if (sscanf(line, " %31[^= ] = %d", key, &value) != 2) {
			continue;
		}
		if (strcmp(key, "WaveBonus") == 0)		s_brainWaveBonus = value;
		else if (strcmp(key, "Waves") == 0)		s_brainWaves = value;
	}
	fclose(f);
	clampBrain();

	char buf[100];
	sprintf(buf, "brain loaded (V2): WaveBonus=%d  Waves judged=%d", s_brainWaveBonus, s_brainWaves);
	botLog(buf);
}

static void saveBrain()
{
	FILE *f = fopen("AIBoostBrain.txt", "w");
	if (f == nullptr) {
		return;
	}
	fprintf(f, "WaveBonus=%d\nWaves=%d\n", s_brainWaveBonus, s_brainWaves);
	fclose(f);
}

static void loadBotConfig()
{
	if (s_botConfigLoaded) {
		return;
	}
	s_botConfigLoaded = true;

	FILE *f = fopen("AIBoost.txt", "r");
	if (f == nullptr) {
		botLog("AIBoost.txt NOT found - using V2 defaults");
		return;
	}
	char line[128];
	while (fgets(line, sizeof(line), f)) {
		char key[64];
		int value = 0;
		if (line[0] == '#' || line[0] == ';') {
			continue;
		}
		if (sscanf(line, " %63[^= ] = %d", key, &value) != 2) {
			continue;
		}
		if (strcmp(key, "StartBonus") == 0)				s_botStartBonus = value;
		else if (strcmp(key, "MaxBonus") == 0)			s_botMaxBonus = value;
		else if (strcmp(key, "WarmupSeconds") == 0)		s_botWarmupSeconds = value;
		else if (strcmp(key, "RampSeconds") == 0)		s_botRampSeconds = value;
		else if (strcmp(key, "OnlyBrutal") == 0)		s_botOnlyBrutal = value;
		else if (strcmp(key, "AttackStartSeconds") == 0)	s_botAttackStartSeconds = value;
		else if (strcmp(key, "AttackMinUnits") == 0)		s_botAttackMinUnits = value;
		else if (strcmp(key, "AttackCheckSeconds") == 0)	s_botAttackCheckSeconds = value;
		else if (strcmp(key, "WaveGrowSeconds") == 0)		s_botWaveGrowSeconds = value;
		else if (strcmp(key, "MaxWaveUnits") == 0)			s_botMaxWaveUnits = value;
		else if (strcmp(key, "JudgeSeconds") == 0)			s_botJudgeSeconds = value;
	}
	fclose(f);

	if (s_botStartBonus < 0)	s_botStartBonus = 0;
	if (s_botStartBonus > 500)	s_botStartBonus = 500;
	if (s_botMaxBonus < 0)		s_botMaxBonus = 0;
	if (s_botMaxBonus > 500)	s_botMaxBonus = 500;
	if (s_botWarmupSeconds < 0)	s_botWarmupSeconds = 0;
	if (s_botRampSeconds < 0)	s_botRampSeconds = 0;
	if (s_botAttackStartSeconds < 0)	s_botAttackStartSeconds = 0;
	if (s_botAttackMinUnits < 1)		s_botAttackMinUnits = 1;
	if (s_botAttackCheckSeconds < 2)	s_botAttackCheckSeconds = 2;
	if (s_botWaveGrowSeconds < 0)		s_botWaveGrowSeconds = 0;
	if (s_botJudgeSeconds < 20)			s_botJudgeSeconds = 20;
	if (s_botMaxWaveUnits < s_botAttackMinUnits)	s_botMaxWaveUnits = s_botAttackMinUnits;

	botLog("AIBoost.txt loaded (V2 engine active)");
}

static void applyTrainingBotIncome( Player *player, GameDifficulty difficulty )
{
	loadBotConfig();

	if (s_botOnlyBrutal != 0 && difficulty != DIFFICULTY_HARD) {
		return;
	}

	UnsignedInt frame = TheGameLogic->getFrame();
	if (frame % LOGICFRAMES_PER_SECOND != 0) {
		return;
	}

	Int seconds = (Int)(frame / LOGICFRAMES_PER_SECOND);
	if (seconds < s_botWarmupSeconds) {
		return;
	}

	Int bonus = s_botStartBonus;
	if (s_botRampSeconds > 0 && s_botMaxBonus > s_botStartBonus) {
		Int elapsed = seconds - s_botWarmupSeconds;
		if (elapsed > s_botRampSeconds) {
			elapsed = s_botRampSeconds;
		}
		bonus = s_botStartBonus + ((s_botMaxBonus - s_botStartBonus) * elapsed) / s_botRampSeconds;
	}
	if (bonus > 0) {
		player->getMoney()->deposit( (UnsignedInt)bonus, FALSE );
	}
}

static Bool getBaseCenterAndSpread( Player *player, Coord3D *center, Real *maxDistSqr )
{
	Real sumX = 0.0f;
	Real sumY = 0.0f;
	Int count = 0;

	for (Int pass = 0; pass < 2; pass++)
	{
		Player::PlayerTeamList::const_iterator it;
		for (it = player->getPlayerTeams()->begin(); it != player->getPlayerTeams()->end(); ++it)
		{
			for (DLINK_ITERATOR<Team> teamIter = (*it)->iterate_TeamInstanceList(); !teamIter.done(); teamIter.advance())
			{
				Team *team = teamIter.cur();
				if (!team) {
					continue;
				}
				for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance())
				{
					Object *obj = objIter.cur();
					if (!obj) {
						continue;
					}
					if (!obj->isKindOf(KINDOF_STRUCTURE)) {
						continue;
					}
					if (obj->isKindOf(KINDOF_CONSERVATIVE_BUILDING)) {
						continue;
					}
					const Coord3D *pos = obj->getPosition();
					if (pass == 0) {
						sumX += pos->x;
						sumY += pos->y;
						count++;
						center->z = pos->z;
					} else {
						Real dx = pos->x - center->x;
						Real dy = pos->y - center->y;
						Real d2 = dx*dx + dy*dy;
						if (d2 > *maxDistSqr) {
							*maxDistSqr = d2;
						}
					}
				}
			}
		}
		if (pass == 0) {
			if (count == 0) {
				return false;
			}
			center->x = sumX / count;
			center->y = sumY / count;
			*maxDistSqr = 0.0f;
		}
	}
	return true;
}

static void applyTrainingBotAttack( Player *me, Player *enemy, GameDifficulty difficulty )
{
	loadBotConfig();

	if (s_botOnlyBrutal != 0 && difficulty != DIFFICULTY_HARD) {
		return;
	}
	if (enemy == nullptr) {
		return;
	}

	UnsignedInt frame = TheGameLogic->getFrame();

	// Reset match state on new game
	if (frame < s_botLastFrame) {
		for (Int i = 0; i < BOT_MAX_PLAYERS; i++) {
			s_waveCount[i] = 0;
			s_lastAttackSeconds[i] = 0;
		}
	}
	s_botLastFrame = frame;

	if (frame % (UnsignedInt)(s_botAttackCheckSeconds * LOGICFRAMES_PER_SECOND) != 0) {
		return;
	}
	loadBrain();

	Int idx = me->getPlayerIndex();
	if (idx < 0 || idx >= BOT_MAX_PLAYERS) {
		return;
	}

	// Judge the last wave
	if (s_waveCount[idx] > 0 && frame >= s_waveJudgeFrame[idx]) {
		Int launched = s_waveCount[idx];
		Int alive = 0;
		for (Int i = 0; i < launched; i++) {
			if (TheGameLogic->findObjectByID(s_waveIds[idx][i]) != nullptr) {
				alive++;
			}
		}
		Int percent = (alive * 100) / launched;
		Int change = 0;
		if (percent < 20)		change = 2;		// completely wiped out: grow slightly
		else if (percent < 35)	change = 1;		// heavy losses: +1
		else if (percent > 60)	change = -1;	// strong push: keep pressure high
		s_brainWaveBonus += change;
		s_brainWaves++;
		clampBrain();
		saveBrain();
		s_waveCount[idx] = 0;

		char msg[160];
		sprintf(msg, "WAVE RESULT: launched=%d alive=%d (%d%%) -> WaveBonus=%d (judged: %d)",
			launched, alive, percent, s_brainWaveBonus, s_brainWaves);
		botLog(msg);
	}

	Int seconds = (Int)(frame / LOGICFRAMES_PER_SECOND);
	if (seconds < s_botAttackStartSeconds) {
		return;
	}
	if (s_lastAttackSeconds[idx] == 0) {
		s_lastAttackSeconds[idx] = s_botAttackStartSeconds;
	}

	Coord3D target;
	target.zero();
	Real enemySpread = 0.0f;
	if (!getBaseCenterAndSpread(enemy, &target, &enemySpread)) {
		return;
	}
	Coord3D home;
	home.zero();
	Real homeSpread = 0.0f;
	if (!getBaseCenterAndSpread(me, &home, &homeSpread)) {
		return;
	}
	Real homeRadiusSqr = homeSpread * 2.0f + 40000.0f;

	// Calculate target wave power
	Int wavePowerNeeded = s_botAttackMinUnits;
	if (s_botWaveGrowSeconds > 0) {
		wavePowerNeeded += (seconds - s_botAttackStartSeconds) / s_botWaveGrowSeconds;
	}
	if (wavePowerNeeded > s_botMaxWaveUnits) {
		wavePowerNeeded = s_botMaxWaveUnits;
	}
	wavePowerNeeded += s_brainWaveBonus;
	if (wavePowerNeeded < 4)  wavePowerNeeded = 4;
	if (wavePowerNeeded > 24) wavePowerNeeded = 24;

	// Pass 0: count units and weighted combat power at home (Vehicles/Aircraft = 3 pts, Infantry = 1 pt; divided by 2)
	Int rawUnitsAtHome = 0;
	Int weightedPowerTimes2 = 0;

	Player::PlayerTeamList::const_iterator it;
	for (it = me->getPlayerTeams()->begin(); it != me->getPlayerTeams()->end(); ++it)
	{
		for (DLINK_ITERATOR<Team> teamIter = (*it)->iterate_TeamInstanceList(); !teamIter.done(); teamIter.advance())
		{
			Team *team = teamIter.cur();
			if (!team) continue;
			for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance())
			{
				Object *obj = objIter.cur();
				if (!obj) continue;
				if (obj->isKindOf(KINDOF_STRUCTURE) || obj->isKindOf(KINDOF_DOZER) || obj->isKindOf(KINDOF_HARVESTER)) {
					continue;
				}
				if (!obj->isKindOf(KINDOF_INFANTRY) && !obj->isKindOf(KINDOF_VEHICLE) && !obj->isKindOf(KINDOF_AIRCRAFT)) {
					continue;
				}
				if (obj->getAIUpdateInterface() == nullptr) continue;

				const Coord3D *pos = obj->getPosition();
				Real dx = pos->x - home.x;
				Real dy = pos->y - home.y;
				if (dx*dx + dy*dy > homeRadiusSqr) continue;

				rawUnitsAtHome++;
				if (obj->isKindOf(KINDOF_VEHICLE) || obj->isKindOf(KINDOF_AIRCRAFT)) {
					weightedPowerTimes2 += 3; // 1.5 power per tank/aircraft
				} else {
					weightedPowerTimes2 += 1; // 0.5 power per infantry
				}
			}
		}
	}

	Int currentPower = weightedPowerTimes2 / 2;
	Int idleDuration = seconds - s_lastAttackSeconds[idx];
	Bool isStalled = (idleDuration >= 90 && rawUnitsAtHome >= 6); // Panic trigger if stuck waiting 90s+

	// Decide whether to launch attack
	if (currentPower < wavePowerNeeded && !isStalled) {
		char buf[220];
		sprintf(buf, "t=%ds  units=%d (power=%d/%d)  bonus=%d  wait=%ds  sent=0",
			seconds, rawUnitsAtHome, currentPower, wavePowerNeeded, s_brainWaveBonus, idleDuration);
		botLog(buf);
		return;
	}

	// If stalled, reduce learned bonus so the AI adapts downward when pressured
	if (isStalled && s_brainWaveBonus > -3) {
		s_brainWaveBonus -= 2;
		clampBrain();
		saveBrain();
		botLog("STALL BREAKER TRIGGERED: launching available forces and lowering WaveBonus");
	}

	// Leave 25% (minimum 3 units) as base defense garrison!
	Int defendersToKeep = rawUnitsAtHome / 4;
	if (defendersToKeep < 3) defendersToKeep = 3;
	Int maxToSend = rawUnitsAtHome - defendersToKeep;
	if (maxToSend < 1) return;

	Int sent = 0;
	Bool trackThisWave = (s_waveCount[idx] == 0);
	Int trackedCount = 0;

	for (it = me->getPlayerTeams()->begin(); it != me->getPlayerTeams()->end(); ++it)
	{
		if (sent >= maxToSend) break;
		for (DLINK_ITERATOR<Team> teamIter = (*it)->iterate_TeamInstanceList(); !teamIter.done(); teamIter.advance())
		{
			if (sent >= maxToSend) break;
			Team *team = teamIter.cur();
			if (!team) continue;
			for (DLINK_ITERATOR<Object> objIter = team->iterate_TeamMemberList(); !objIter.done(); objIter.advance())
			{
				if (sent >= maxToSend) break;
				Object *obj = objIter.cur();
				if (!obj) continue;
				if (obj->isKindOf(KINDOF_STRUCTURE) || obj->isKindOf(KINDOF_DOZER) || obj->isKindOf(KINDOF_HARVESTER)) {
					continue;
				}
				if (!obj->isKindOf(KINDOF_INFANTRY) && !obj->isKindOf(KINDOF_VEHICLE) && !obj->isKindOf(KINDOF_AIRCRAFT)) {
					continue;
				}
				AIUpdateInterface *ai = obj->getAIUpdateInterface();
				if (ai == nullptr) continue;

				const Coord3D *pos = obj->getPosition();
				Real dx = pos->x - home.x;
				Real dy = pos->y - home.y;
				if (dx*dx + dy*dy > homeRadiusSqr) continue;

				ai->aiAttackMoveToPosition( &target, 0x7fffffff, CMD_FROM_AI );
				sent++;
				if (trackThisWave && trackedCount < BOT_MAX_TRACKED) {
					s_waveIds[idx][trackedCount] = obj->getID();
					trackedCount++;
				}
			}
		}
	}

	if (sent > 0) {
		s_lastAttackSeconds[idx] = seconds;
	}
	if (trackThisWave && trackedCount > 0) {
		s_waveCount[idx] = trackedCount;
		s_waveJudgeFrame[idx] = frame + (UnsignedInt)(s_botJudgeSeconds * LOGICFRAMES_PER_SECOND);
	}

	char buf[220];
	sprintf(buf, "t=%ds  units=%d (power=%d/%d)  bonus=%d  sent=%d (kept %d defending)",
		seconds, rawUnitsAtHome, currentPower, wavePowerNeeded, s_brainWaveBonus, sent, defendersToKeep);
	botLog(buf);
}