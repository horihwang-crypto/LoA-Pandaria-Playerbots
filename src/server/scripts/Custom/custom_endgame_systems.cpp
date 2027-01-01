/*
 * Custom Endgame Systems for LoA Pandaria 5.4.8
 * - Boss Kill Rewards (Battle Coins + Upgrade/Awakening Scrolls)
 * - Paragon Level System (Post-90 XP, +Stat% per level, !정복자 / !paragon)
 * - Awakened Legacy Legendary (190101-190114) Level 90 Proc & Effect Scaling
 */

#include "ScriptMgr.h"
#include "Chat.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "Group.h"
#include "Item.h"
#include "Mail.h"
#include "Map.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SpellAuras.h"
#include "SpellInfo.h"
#include "Unit.h"
#include "World.h"
#include "WorldSession.h"
#include <algorithm>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace
{
    enum CustomEndgameItems : uint32
    {
        ITEM_SCROLL_UPGRADE_1        = 190001,
        ITEM_SCROLL_UPGRADE_MAX      = 190002,
        ITEM_SCROLL_AWAKEN_LEGENDARY = 190003,

        ITEM_AWAKENED_SULFURAS       = 190101,
        ITEM_AWAKENED_THUNDERFURY    = 190102,
        ITEM_AWAKENED_ATIESH_MAGE    = 190103,
        ITEM_AWAKENED_ATIESH_LOCK    = 190104,
        ITEM_AWAKENED_ATIESH_PRIEST  = 190105,
        ITEM_AWAKENED_ATIESH_DRUID   = 190106,
        ITEM_AWAKENED_WARGLAIVE_MH   = 190107,
        ITEM_AWAKENED_WARGLAIVE_OH   = 190108,
        ITEM_AWAKENED_THORIDAL       = 190109,
        ITEM_AWAKENED_VALANYR        = 190110,
        ITEM_AWAKENED_SHADOWMOURNE   = 190111,
        ITEM_AWAKENED_DRAGONWRATH    = 190112,
        ITEM_AWAKENED_GOLAD          = 190113,
        ITEM_AWAKENED_TIRIOSH        = 190114,
    };

    struct ParagonState
    {
        uint32 level = 0;
        uint64 xp = 0;
        float appliedPct = 0.0f;
        uint32 dirtyKills = 0;
    };

    std::mutex g_paragonMutex;
    std::unordered_map<uint32, ParagonState> g_paragonCache;

    uint64 GetParagonRequiredXP(uint32 level)
    {
        return 10000ULL + uint64(level) * 2500ULL;
    }

    void SaveParagonToDB(uint32 guidLow, uint32 level, uint64 xp)
    {
        CharacterDatabase.PExecute(
            "REPLACE INTO character_paragon (guid, paragon_level, paragon_xp) VALUES (%u, %u, " UI64FMTD ")",
            guidLow, level, xp);
    }

    void ApplyParagonStatPct(Player* player, float oldPct, float newPct)
    {
        if (!player)
            return;

        if (oldPct > 0.0f)
        {
            for (int i = STAT_STRENGTH; i < MAX_STATS; ++i)
                player->HandleStatModifier(UnitMods(UNIT_MOD_STAT_START + i), TOTAL_PCT, oldPct, false);
        }

        if (newPct > 0.0f)
        {
            for (int i = STAT_STRENGTH; i < MAX_STATS; ++i)
                player->HandleStatModifier(UnitMods(UNIT_MOD_STAT_START + i), TOTAL_PCT, newPct, true);
        }
    }

    void GiveRewardItemOrMail(Player* player, uint32 itemEntry, char const* subject, char const* body)
    {
        if (!player || !sObjectMgr->GetItemTemplate(itemEntry))
            return;

        if (player->AddItem(itemEntry, 1))
            return;

        CharacterDatabaseTransaction trans = CharacterDatabase.BeginTransaction();
        MailDraft draft(subject, body);
        if (Item* item = Item::CreateItem(itemEntry, 1, player))
        {
            item->SaveToDB(trans);
            draft.AddItem(item);
        }
        draft.SendMailTo(trans, MailReceiver(player, player->GetGUID().GetCounter()), MailSender(MAIL_NORMAL, 0, MAIL_STATIONERY_GM));
        CharacterDatabase.CommitTransaction(trans);
    }

    std::string FormatRewardItemLink(Player* player, uint32 entry)
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
        if (!proto)
            return "";

        std::string name = proto->Name1;
        int32 locIdx = player->GetSession()->GetSessionDbLocaleIndex();
        if (locIdx >= 0)
            if (ItemLocale const* loc = sObjectMgr->GetItemLocale(entry))
                ObjectMgr::GetLocaleStringOld(loc->Name, locIdx, name);

        uint32 color = proto->Quality < MAX_ITEM_QUALITY ? ItemQualityColors[proto->Quality] : 0xffffffff;
        std::ostringstream oss;
        oss << "|c" << std::hex << color << "|Hitem:" << std::dec << entry << ":0:0:0:0:0:0:0:"
            << uint32(player->GetLevel()) << ":0:0:0|h[" << name << "]|h|r";
        return oss.str();
    }

    std::vector<Player*> CollectRealGroupPlayers(Player* killer, Creature* killed)
    {
        std::vector<Player*> players;
        if (!killer || !killed)
            return players;

        if (Group* group = killer->GetGroup())
        {
            for (GroupReference* itr = group->GetFirstMember(); itr != nullptr; itr = itr->next())
            {
                Player* member = itr->GetSource();
                if (!member || !member->GetSession() || member->GetSession()->IsBot())
                    continue;
                if (!member->IsInMap(killed) || !member->IsWithinDistInMap(killed, 150.0f))
                    continue;
                players.push_back(member);
            }
        }
        else if (killer->GetSession() && !killer->GetSession()->IsBot())
        {
            players.push_back(killer);
        }

        return players;
    }

    bool HasEquippedItem(Player* player, uint32 entry)
    {
        if (!player)
            return false;
        if (Item* mh = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND))
            if (mh->GetEntry() == entry)
                return true;
        if (Item* oh = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND))
            if (oh->GetEntry() == entry)
                return true;
        return false;
    }

    bool HasAnyAtieshEquipped(Player* player)
    {
        return HasEquippedItem(player, ITEM_AWAKENED_ATIESH_MAGE) ||
               HasEquippedItem(player, ITEM_AWAKENED_ATIESH_LOCK) ||
               HasEquippedItem(player, ITEM_AWAKENED_ATIESH_PRIEST) ||
               HasEquippedItem(player, ITEM_AWAKENED_ATIESH_DRUID);
    }

    uint32 CountWarglaivesEquipped(Player* player)
    {
        uint32 count = 0;
        if (HasEquippedItem(player, ITEM_AWAKENED_WARGLAIVE_MH)) ++count;
        if (HasEquippedItem(player, ITEM_AWAKENED_WARGLAIVE_OH)) ++count;
        return count;
    }

    uint32 CountFangsEquipped(Player* player)
    {
        uint32 count = 0;
        if (HasEquippedItem(player, ITEM_AWAKENED_GOLAD)) ++count;
        if (HasEquippedItem(player, ITEM_AWAKENED_TIRIOSH)) ++count;
        return count;
    }

    void ProcessBossReward(Player* player, Creature* killed)
    {
        Map* map = killed->GetMap();
        if (!map)
            return;

        bool isRaidOrWorld = map->IsRaid() || killed->isWorldBoss();
        bool isDungeonBoss = killed->IsDungeonBoss() && map->IsDungeon() && !map->IsRaid();
        if (!isRaidOrWorld && !isDungeonBoss)
            return;

        uint32 coinWhole = isRaidOrWorld ? 3 : 1;
        player->AddDonateTokenCount(uint64(coinWhole) * 10000ULL);

        std::vector<uint32> droppedItems;
        if (isRaidOrWorld)
        {
            if (roll_chance_i(60)) droppedItems.push_back(ITEM_SCROLL_UPGRADE_1);
            if (roll_chance_i(15)) droppedItems.push_back(ITEM_SCROLL_UPGRADE_MAX);
            if (roll_chance_i(8))  droppedItems.push_back(ITEM_SCROLL_AWAKEN_LEGENDARY);
        }
        else
        {
            if (roll_chance_i(35)) droppedItems.push_back(ITEM_SCROLL_UPGRADE_1);
            if (roll_chance_i(5))  droppedItems.push_back(ITEM_SCROLL_UPGRADE_MAX);
        }

        std::ostringstream rewardText;
        rewardText << "\xeb\xb0\xb0\xed\x8b\x80\xec\xbd\x94\xec\x9d\xb8 +" << coinWhole;
        for (uint32 itemEntry : droppedItems)
        {
            GiveRewardItemOrMail(player, itemEntry, "\xeb\xb3\xb4\xec\x8a\xa4 \xec\xb2\x98\xec\xb9\x98 \xeb\xb3\xb4\xec\x83\x81", "\xea\xb0\x80\xeb\xb0\xa9\xec\x9d\xb4 \xea\xb0\x80\xeb\x93\x9d \xec\xb0\xa8 \xeb\xb3\xb4\xec\x8a\xa4 \xec\xb2\x98\xec\xb9\x98 \xeb\xb3\xb4\xec\x83\x81\xec\x9d\x84 \xec\x9a\xb0\xed\x8e\xb8\xec\x9c\xbc\xeb\xa1\x9c \xeb\xb3\xb4\xeb\x82\xb4\xeb\x93\x9c\xeb\xa6\xbd\xeb\x8b\x88\xeb\x8b\xa4.");
            rewardText << ", " << FormatRewardItemLink(player, itemEntry);
        }

        if (!droppedItems.empty())
            player->SaveToDB();

        ChatHandler(player->GetSession()).PSendSysMessage(
            "|cff00ccff[\xeb\xb3\xb4\xec\x8a\xa4 \xec\xb2\x98\xec\xb9\x98 \xeb\xb3\xb4\xec\x83\x81]|r %s \xec\xb2\x98\xec\xb9\x98! %s \xed\x9a\x8d\xeb\x93\x9d!",
            isRaidOrWorld ? "\xeb\xa0\x88\xec\x9d\xb4\xeb\x93\x9c/\xed\x95\x84\xeb\x93\x9c \xeb\xb3\xb4\xec\x8a\xa4" : "\xeb\x8d\x98\xec\xa0\x84 \xeb\xb3\xb4\xec\x8a\xa4",
            rewardText.str().c_str());
    }

    void ProcessParagonKillXP(Player* player, Creature* killed)
    {
        if (player->GetLevel() < sWorld->getIntConfig(CONFIG_MAX_PLAYER_LEVEL))
            return;
        if (killed->GetLevel() < 85)
            return;

        Map* map = killed->GetMap();
        uint64 gain = 100;
        if (killed->isWorldBoss() || (killed->IsDungeonBoss() && map && map->IsRaid()))
            gain = 6000;
        else if (killed->IsDungeonBoss())
            gain = 2500;
        else
        {
            uint32 rank = killed->GetCreatureTemplate()->rank;
            if (rank == CREATURE_ELITE_RARE || rank == CREATURE_ELITE_RAREELITE)
                gain = 600;
            else if (rank == CREATURE_ELITE_ELITE)
                gain = 350;
        }

        uint32 maxLevel = sWorld->getIntConfig(CONFIG_CUSTOM_PARAGON_MAX_LEVEL);
        float pctPerLevel = sWorld->getFloatConfig(CONFIG_CUSTOM_PARAGON_STAT_PCT_PER_LEVEL);
        uint32 guidLow = player->GetGUID().GetCounter();

        uint32 newLevel = 0;
        uint64 newXP = 0;
        float oldPct = 0.0f;
        float newPct = 0.0f;
        uint32 levelsGained = 0;
        bool shouldSave = false;

        {
            std::lock_guard<std::mutex> lock(g_paragonMutex);
            ParagonState& state = g_paragonCache[guidLow];
            if (state.level >= maxLevel)
                return;

            state.xp += gain;
            oldPct = state.appliedPct;

            while (state.level < maxLevel)
            {
                uint64 req = GetParagonRequiredXP(state.level);
                if (state.xp < req)
                    break;
                state.xp -= req;
                ++state.level;
                ++levelsGained;
            }

            if (state.level >= maxLevel)
                state.xp = 0;

            newLevel = state.level;
            newXP = state.xp;
            if (levelsGained > 0)
            {
                newPct = float(state.level) * pctPerLevel;
                state.appliedPct = newPct;
                state.dirtyKills = 0;
                shouldSave = true;
            }
            else if (++state.dirtyKills >= 10)
            {
                state.dirtyKills = 0;
                shouldSave = true;
            }
        }

        if (levelsGained > 0)
        {
            ApplyParagonStatPct(player, oldPct, newPct);
            ChatHandler(player->GetSession()).PSendSysMessage(
                "|cffffd700[\xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90 \xeb\xa0\x88\xeb\xb2\xa8\xec\x97\x85!]|r \xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90 \xeb\xa0\x88\xeb\xb2\xa8 %u \xeb\x8b\xac\xec\x84\xb1! (\xeb\xaa\xa8\xeb\x93\xa0 \xea\xb8\xb0\xeb\xb3\xb8 \xec\x8a\xa4\xed\x83\xaf +%.1f%% \xec\xa0\x81\xec\x9a\xa9)",
                newLevel, newPct);
        }

        if (shouldSave)
            SaveParagonToDB(guidLow, newLevel, newXP);
    }
}

class custom_endgame_playerscript : public PlayerScript
{
public:
    custom_endgame_playerscript() : PlayerScript("custom_endgame_playerscript") { }

    void OnLogin(Player* player) override
    {
        if (!player || !player->GetSession() || player->GetSession()->IsBot())
            return;

        if (!sWorld->getBoolConfig(CONFIG_CUSTOM_PARAGON_ENABLE))
            return;

        uint32 guidLow = player->GetGUID().GetCounter();
        uint32 level = 0;
        uint64 xp = 0;

        if (QueryResult result = CharacterDatabase.PQuery("SELECT paragon_level, paragon_xp FROM character_paragon WHERE guid = %u", guidLow))
        {
            Field* fields = result->Fetch();
            level = fields[0].GetUInt32();
            xp = fields[1].GetUInt64();
        }

        uint32 maxLevel = sWorld->getIntConfig(CONFIG_CUSTOM_PARAGON_MAX_LEVEL);
        uint32 cappedLevel = std::min(level, maxLevel);
        float newPct = float(cappedLevel) * sWorld->getFloatConfig(CONFIG_CUSTOM_PARAGON_STAT_PCT_PER_LEVEL);

        float oldPct = 0.0f;
        {
            std::lock_guard<std::mutex> lock(g_paragonMutex);
            ParagonState& state = g_paragonCache[guidLow];
            oldPct = state.appliedPct;
            state.level = level;
            state.xp = xp;
            state.appliedPct = newPct;
            state.dirtyKills = 0;
        }

        ApplyParagonStatPct(player, oldPct, newPct);

        if (level > 0)
        {
            ChatHandler(player->GetSession()).PSendSysMessage(
                "|cffffd700[\xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90]|r \xed\x98\x84\xec\x9e\xac \xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90 \xeb\xa0\x88\xeb\xb2\xa8: %u (\xeb\xaa\xa8\xeb\x93\xa0 \xea\xb8\xb0\xeb\xb3\xb8 \xec\x8a\xa4\xed\x83\xaf +%.1f%%) | \xeb\xaa\x85\xeb\xa0\xb9\xec\x96\xb4: !\xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90",
                level, newPct);
        }
    }

    void OnLogout(Player* player) override
    {
        if (!player || !player->GetSession() || player->GetSession()->IsBot())
            return;

        uint32 guidLow = player->GetGUID().GetCounter();
        uint32 level = 0;
        uint64 xp = 0;
        float appliedPct = 0.0f;
        bool found = false;

        {
            std::lock_guard<std::mutex> lock(g_paragonMutex);
            auto itr = g_paragonCache.find(guidLow);
            if (itr != g_paragonCache.end())
            {
                level = itr->second.level;
                xp = itr->second.xp;
                appliedPct = itr->second.appliedPct;
                g_paragonCache.erase(itr);
                found = true;
            }
        }

        if (found)
        {
            ApplyParagonStatPct(player, appliedPct, 0.0f);
            SaveParagonToDB(guidLow, level, xp);
        }
    }

    void OnCreatureKill(Player* killer, Creature* killed) override
    {
        if (!killer || !killed || killed->IsPet() || killed->IsTotem())
            return;

        bool doBoss = sWorld->getBoolConfig(CONFIG_CUSTOM_BOSS_REWARD_ENABLE) &&
                      (killed->IsDungeonBoss() || killed->isWorldBoss()) &&
                      killed->GetLevel() >= sWorld->getIntConfig(CONFIG_CUSTOM_BOSS_REWARD_MIN_LEVEL);
        bool doParagon = sWorld->getBoolConfig(CONFIG_CUSTOM_PARAGON_ENABLE);

        if (!doBoss && !doParagon)
            return;

        std::vector<Player*> recipients = CollectRealGroupPlayers(killer, killed);
        for (Player* member : recipients)
        {
            if (doBoss)
                ProcessBossReward(member, killed);
            if (doParagon)
                ProcessParagonKillXP(member, killed);
        }
    }

    void OnChat(Player* player, uint32 /*type*/, uint32 /*lang*/, std::string& msg) override
    {
        if (!player || !player->GetSession() || player->GetSession()->IsBot())
            return;

        if (msg != "!\xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90" && msg != "!paragon")
            return;

        msg.clear();

        if (!sWorld->getBoolConfig(CONFIG_CUSTOM_PARAGON_ENABLE))
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90]|r \xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90 \xeb\xa0\x88\xeb\xb2\xa8 \xec\x8b\x9c\xec\x8a\xa4\xed\x85\x9c\xec\x9d\xb4 \xeb\xb9\x84\xed\x99\x9c\xec\x84\xb1\xed\x99\x94\xeb\x90\x98\xec\x96\xb4 \xec\x9e\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4.");
            return;
        }

        uint32 guidLow = player->GetGUID().GetCounter();
        uint32 level = 0;
        uint64 xp = 0;
        float pct = 0.0f;

        {
            std::lock_guard<std::mutex> lock(g_paragonMutex);
            auto itr = g_paragonCache.find(guidLow);
            if (itr != g_paragonCache.end())
            {
                level = itr->second.level;
                xp = itr->second.xp;
                pct = itr->second.appliedPct;
            }
        }

        uint32 maxLevel = sWorld->getIntConfig(CONFIG_CUSTOM_PARAGON_MAX_LEVEL);
        uint64 req = GetParagonRequiredXP(level);
        double progress = (level >= maxLevel || req == 0) ? 100.0 : (double(xp) * 100.0 / double(req));

        ChatHandler(player->GetSession()).PSendSysMessage(
            "|cffffd700[\xec\xa0\x95\xeb\xb3\xb5\xec\x9e\x90 \xec\xa0\x95\xeb\xb3\xb4]|r \xeb\xa0\x88\xeb\xb2\xa8: %u / %u | \xea\xb2\xbd\xed\x97\x98\xec\xb9\x98: " UI64FMTD " / " UI64FMTD " (%.1f%%) | \xeb\xaa\xa8\xeb\x93\xa0 \xea\xb8\xb0\xeb\xb3\xb8 \xec\x8a\xa4\xed\x83\xaf: +%.1f%%",
            level, maxLevel, xp, req, progress, pct);
    }
};

class custom_awakened_legendary_unitscript : public UnitScript
{
public:
    custom_awakened_legendary_unitscript() : UnitScript("custom_awakened_legendary_unitscript") { }

    void ModifySpellDamageTaken(Unit* /*target*/, Unit* attacker, int32& damage, SpellInfo const* spellInfo) override
    {
        if (damage <= 0 || !attacker || !spellInfo || !sWorld->getBoolConfig(CONFIG_CUSTOM_AWAKENED_LEGENDARY_PROC_ENABLE))
            return;

        Player* player = attacker->ToPlayer();
        if (!player)
            return;

        float ap = player->GetTotalAttackPowerValue(BASE_ATTACK);
        switch (spellInfo->Id)
        {
            case 21162: // Sulfuras Fireball
                if (HasEquippedItem(player, ITEM_AWAKENED_SULFURAS))
                    damage = std::max<int32>(damage, int32(35000.0f + ap * 0.8f));
                break;
            case 21142: // Sulfuras Immolation reflect
                if (HasEquippedItem(player, ITEM_AWAKENED_SULFURAS))
                    damage = std::max<int32>(damage, int32(12000.0f + ap * 0.3f));
                break;
            case 21992: // Thunderfury Lightning proc
                if (HasEquippedItem(player, ITEM_AWAKENED_THUNDERFURY))
                    damage = std::max<int32>(damage, int32(32000.0f + ap * 0.65f));
                break;
            case 71904: // Shadowmourne Chaos Bane
                if (HasEquippedItem(player, ITEM_AWAKENED_SHADOWMOURNE))
                    damage = std::max<int32>(damage, int32(95000.0f + ap * 1.5f));
                break;
            default:
                break;
        }

        if (HasAnyAtieshEquipped(player))
            AddPct(damage, 8);
        if (HasEquippedItem(player, ITEM_AWAKENED_THORIDAL))
            AddPct(damage, 10);

        uint32 wg = CountWarglaivesEquipped(player);
        if (wg > 0)
            AddPct(damage, wg >= 2 ? 10 : 5);

        uint32 fangs = CountFangsEquipped(player);
        if (fangs > 0)
            AddPct(damage, fangs >= 2 ? 10 : 5);
    }

    void ModifyPeriodicDamageAurasTick(Unit* /*target*/, Unit* attacker, int32& damage, SpellInfo const* spellInfo) override
    {
        if (damage <= 0 || !attacker || !spellInfo || !sWorld->getBoolConfig(CONFIG_CUSTOM_AWAKENED_LEGENDARY_PROC_ENABLE))
            return;

        Player* player = attacker->ToPlayer();
        if (!player)
            return;

        if (spellInfo->Id == 21162 && HasEquippedItem(player, ITEM_AWAKENED_SULFURAS))
        {
            float ap = player->GetTotalAttackPowerValue(BASE_ATTACK);
            damage = std::max<int32>(damage, int32(6000.0f + ap * 0.15f));
        }

        if (HasAnyAtieshEquipped(player))
            AddPct(damage, 8);
    }

    void ModifyMeleeDamage(Unit* /*target*/, Unit* attacker, uint32& damage) override
    {
        if (damage == 0 || !attacker || !sWorld->getBoolConfig(CONFIG_CUSTOM_AWAKENED_LEGENDARY_PROC_ENABLE))
            return;

        Player* player = attacker->ToPlayer();
        if (!player)
            return;

        uint32 wg = CountWarglaivesEquipped(player);
        if (wg > 0)
            AddPct(damage, wg >= 2 ? 12 : 5);

        if (HasEquippedItem(player, ITEM_AWAKENED_THORIDAL))
            AddPct(damage, 10);

        uint32 fangs = CountFangsEquipped(player);
        if (fangs > 0)
            AddPct(damage, fangs >= 2 ? 12 : 5);

        if (HasEquippedItem(player, ITEM_AWAKENED_SHADOWMOURNE))
        {
            if (Aura const* aura = player->GetAura(71905)) // Soul Fragment stacks
                AddPct(damage, float(aura->GetStackAmount()) * 1.5f);
            if (player->HasAura(73422)) // Chaos Bane buff
                AddPct(damage, 15);
        }
    }

    void ModifyHealReceived(Unit* /*target*/, Unit* healer, uint32& heal, SpellInfo const* /*spellInfo*/) override
    {
        if (heal == 0 || !healer || !sWorld->getBoolConfig(CONFIG_CUSTOM_AWAKENED_LEGENDARY_PROC_ENABLE))
            return;

        Player* player = healer->ToPlayer();
        if (!player)
            return;

        if (HasEquippedItem(player, ITEM_AWAKENED_VALANYR) ||
            HasEquippedItem(player, ITEM_AWAKENED_ATIESH_PRIEST) ||
            HasEquippedItem(player, ITEM_AWAKENED_ATIESH_DRUID))
        {
            AddPct(heal, 8);
        }
    }
};

void AddSC_custom_endgame_systems()
{
    new custom_endgame_playerscript();
    new custom_awakened_legendary_unitscript();
}
