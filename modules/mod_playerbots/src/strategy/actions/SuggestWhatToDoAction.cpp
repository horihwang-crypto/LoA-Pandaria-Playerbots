/*
 * Ported from AC mod-playerbots Ai/Base/Actions/SuggestWhatToDoAction.cpp (#322). 5.4.8 adaptations:
 *  - AC keeps the "last said"/"suggest what to do" cooldown in the LastSaidValue (AC Ai/Base/Value/
 *    LastSaidValue.h:15-22, default time(nullptr) - 120). This fork has no "last said" value, and
 *    registering one needs ValueContext.h (a shared header), so the same per-bot timestamp is kept in a
 *    file-local map keyed by the bot's GUID (same default, same Set after every Execute).
 *  - AiPlayerbot.RandomBotSuggestDungeons is read locally (AC PlayerbotAIConfig.cpp:299, default 1 on
 *    both AC and this fork's playerbots.conf.dist) instead of being added to PlayerbotAIConfig.h.
 *  - RandomPlayerbotMgr::GetSellMultiplier is not exposed on this fork; the same reimplementation
 *    TradeStatusAction.cpp:140 uses (AC RandomPlayerbotMgr.cpp "sellmultiplier", urand(80,250)/100) is
 *    kept file-local.
 *  - AC's instance / faction tables are copied verbatim (WotLK-era); Mists-only dungeons/factions are not
 *    added (follow-up, would extend AC's pattern).
 */

#include "SuggestWhatToDoAction.h"

#include "AiFactory.h"
#include "BroadcastHelper.h"
#include "Config.h"
#include "Event.h"
#include "ItemVisitors.h"
#include "ObjectMgr.h"
#include "Playerbots.h"
#include "QuestDef.h"
#include "SharedDefines.h"
#include "World.h"

#include <functional>
#include <map>
#include <mutex>

namespace
{
    // See the file header: stand-in for AC's "last said" value, qualifier "suggest what to do".
    std::mutex lastSaidLock;
    std::map<uint64, time_t> lastSaidSuggest;

    std::string LocalizeFactionName(std::string const& en)
    {
        if (sWorld->GetDefaultDbcLocale() != LOCALE_koKR) return en;
        static std::map<std::string, char const*> const kKo = {
            { "Argent Dawn", "\xEC\x9D\x80\xEB\xB9\x9B\x20\xEC\x97\xAC\xEB\xAA\x85\xED\x9A\x8C" }, // Argent Dawn
            { "Bloodsail Buccaneers", "\xEB\xB6\x89\xEC\x9D\x80\xED\x95\xB4\xEC\xA0\x81\xEB\x8B\xA8" }, // Bloodsail Buccaneers
            { "Brood of Nozdormu", "\xEB\x85\xB8\xEC\xA6\x88\xEB\x8F\x84\xEB\xA5\xB4\xEB\xAC\xB4\x20\xED\x98\x88\xEC\xA1\xB1" }, // Brood of Nozdormu
            { "Cenarion Circle", "\xEC\x84\xB8\xEB\x82\x98\xEB\xA6\xAC\xEC\x98\xA8\x20\xEC\x9D\x98\xED\x9A\x8C" }, // Cenarion Circle
            { "Darkmoon Faire", "\xEB\x8B\xA4\xED\x81\xAC\xEB\xAC\xB8\x20\xEC\x9C\xA0\xEB\x9E\x91\xEB\x8B\xA8" }, // Darkmoon Faire
            { "Hydraxian Waterlords", "\xED\x9E\x88\xEB\x93\x9C\xEB\x9D\xBD\xEC\x8B\x9C\xEC\x95\x88\x20\xEB\xAC\xBC\xEC\x9D\x98\x20\xEA\xB5\xB0\xEC\xA3\xBC" }, // Hydraxian Waterlords
            { "Ravenholdt", "\xEB\x9D\xBC\xEB\xB2\xA4\xED\x99\x80\xED\x8A\xB8" }, // Ravenholdt
            { "Thorium Brotherhood", "\xED\x86\xA0\xEB\xA5\xA8\x20\xEB\x8C\x80\xEC\x9E\xA5\xEC\xA1\xB0\xED\x95\xA9" }, // Thorium Brotherhood
            { "Timbermaw Hold", "\xEB\x82\x98\xEB\xAC\xB4\xEA\xB5\xAC\xEB\xA0\x81\x20\xEC\x9A\x94\xEC\x83\x88" }, // Timbermaw Hold
            { "Wintersaber Trainers", "\xEB\x88\x88\xED\x98\xB8\xEB\x9E\x91\xEC\x9D\xB4\x20\xEC\xA1\xB0\xEB\xA0\xA8\xEC\x82\xAC" }, // Wintersaber Trainers
            { "Booty Bay", "\xEB\xAC\xB4\xEB\xB2\x95\xED\x95\xAD" }, // Booty Bay
            { "Everlook", "\xEB\x88\x88\xEB\xA7\x9D\xEB\xA3\xA8\x20\xEB\xA7\x88\xEC\x9D\x84" }, // Everlook
            { "Gadgetzan", "\xEA\xB0\x80\xEC\xA0\xAF\xEC\x9E\x94" }, // Gadgetzan
            { "Ratchet", "\xED\x86\xB1\xEB\x8B\x88\xED\x95\xAD" }, // Ratchet
            { "Ashtongue Deathsworn", "\xEC\x9E\xBF\xEB\xB9\x9B\xED\x98\x93\xEB\xB0\x94\xEB\x8B\xA5\x20\xEA\xB2\xB0\xEC\x82\xAC\xEB\x8B\xA8" }, // Ashtongue Deathsworn
            { "Cenarion Expedition", "\xEC\x84\xB8\xEB\x82\x98\xEB\xA6\xAC\xEC\x98\xA8\x20\xEC\x9B\x90\xEC\xA0\x95\xEB\x8C\x80" }, // Cenarion Expedition
            { "The Consortium", "\xEB\xAC\xB4\xEC\x97\xAD\xEC\x97\xB0\xED\x95\xA9" }, // The Consortium
            { "Honor Hold", "\xEB\xAA\x85\xEC\x98\x88\xEC\x9D\x98\x20\xEC\x9A\x94\xEC\x83\x88" }, // Honor Hold
            { "Keepers of Time", "\xEC\x8B\x9C\xEA\xB0\x84\xEC\x9D\x98\x20\xEC\x88\x98\xED\x98\xB8\xEC\x9E\x90" }, // Keepers of Time
            { "Netherwing", "\xED\x99\xA9\xEC\xB2\x9C\xEC\x9D\x98\x20\xEC\x9A\xA9\xEA\xB5\xB0\xEB\x8B\xA8" }, // Netherwing
            { "Ogri'la", "\xEC\x98\xA4\xEA\xB7\xB8\xEB\xA6\xB4\xEB\x9D\xBC" }, // Ogri'la
            { "The Scale of the Sands", "\xEC\x8B\x9C\xEA\xB0\x84\xEC\x9D\x98\x20\xEC\xA4\x91\xEC\x9E\xAC\xEC\x9E\x90" }, // The Scale of the Sands
            { "Sporeggar", "\xEC\x8A\xA4\xED\x8F\xAC\xEC\x96\xB4\xEA\xB0\x80\xEB\xA5\xB4" }, // Sporeggar
            { "Tranquillien", "\xED\x8A\xB8\xEB\x9E\x9C\xED\x80\xBC\xEB\xA6\xAC\xEC\x97\x94" }, // Tranquillien
            { "The Violet Eye", "\xEB\xB3\xB4\xEB\x9E\x8F\xEB\xB9\x9B\x20\xEB\x88\x88" }, // The Violet Eye
            { "Argent Crusade", "\xEC\x9D\x80\xEB\xB9\x9B\xEC\x8B\xAD\xEC\x9E\x90\xEA\xB5\xB0" }, // Argent Crusade
            { "Ashen Verdict", "\xEC\x9E\xBF\xEB\xB9\x9B\x20\xEC\x84\xA0\xEA\xB3\xA0\xEB\x8B\xA8" }, // Ashen Verdict
            { "The Kalu'ak", "\xEC\xB9\xBC\xEB\xA3\xA8\xEC\x95\x84\xED\x81\xAC" }, // The Kalu'ak
            { "Kirin Tor", "\xED\x82\xA4\xEB\xA6\xB0\x20\xED\x86\xA0" }, // Kirin Tor
            { "Knights of the Ebon Blade", "\xEC\xB9\xA0\xED\x9D\x91\xEC\x9D\x98\x20\xEA\xB8\xB0\xEC\x82\xAC\xEB\x8B\xA8" }, // Knights of the Ebon Blade
            { "The Sons of Hodir", "\xED\x98\xB8\xEB\x94\x94\xEB\xA5\xB4\xEC\x9D\x98\x20\xED\x9B\x84\xEC\x98\x88" }, // The Sons of Hodir
            { "The Wyrmrest Accord", "\xEA\xB3\xA0\xEB\xA3\xA1\xEC\x89\xBC\xED\x84\xB0\x20\xEC\x82\xAC\xEC\x9B\x90\x20\xEC\x9A\xA9\xEA\xB5\xB0\xEB\x8B\xA8" }, // The Wyrmrest Accord
            { "The Golden Lotus", "\xED\x99\xA9\xEA\xB8\x88\x20\xEC\x97\xB0\xEA\xBD\x83" }, // The Golden Lotus
            { "Shado-Pan", "\xEC\x9D\x8C\xEC\x98\x81\xED\x8C\x8C" }, // Shado-Pan
            { "The Klaxxi", "\xED\x81\xB4\xEB\x9D\xBD\xEC\x8B\x9C" }, // The Klaxxi
            { "Order of the Cloud Serpent", "\xEC\x9A\xB4\xEB\xA3\xA1\xEB\x8B\xA8" }, // Order of the Cloud Serpent
            { "The August Celestials", "\xEC\x9C\x84\xEB\x8C\x80\xED\x95\x9C\x20\xEC\xB2\x9C\xEC\x8B\xA0\xED\x9A\x8C" }, // The August Celestials
            { "The Tillers", "\xEB\x86\x8D\xEC\x82\xAC\xEA\xBE\xBC\x20\xEC\x97\xB0\xED\x95\xA9" }, // The Tillers
            { "The Lorewalkers", "\xEC\xA0\x84\xEC\x8A\xB9\xEC\xA7\x80\xEA\xB8\xB0" }, // The Lorewalkers
            { "The Anglers", "\xEA\xB0\x95\xED\x83\x9C\xEA\xB3\xB5" }, // The Anglers
            { "Dominance Offensive", "\xEC\xA7\x80\xEB\xB0\xB0\xEB\xA0\xB9\x20\xEC\x84\xA0\xEB\xB4\x89\xEB\x8C\x80" }, // Dominance Offensive
            { "Operation: Shieldwall", "\xEC\xB2\xA0\xEB\xB2\xBD\xEB\xB0\xA9\xED\x8C\xA8\x20\xEC\x9E\x91\xEC\xA0\x84\xEB\x8C\x80" }, // Operation: Shieldwall
            { "Kirin Tor Offensive", "\xED\x82\xA4\xEB\xA6\xB0\x20\xED\x86\xA0\x20\xEC\x84\xA0\xEB\xB4\x89\xEB\x8C\x80" }, // Kirin Tor Offensive
            { "Sunreaver Onslaught", "\xEC\x84\xA0\xEB\xA6\xAC\xEB\xB2\x84\x20\xEB\x8F\x8C\xEA\xB2\xA9\xEB\x8C\x80" }, // Sunreaver Onslaught
            { "Emperor Shaohao", "\xED\x99\xA9\xEC\xA0\x9C\x20\xEC\x83\xA4\xEC\x98\xA4\xED\x95\x98\xEC\x98\xA4" }, // Emperor Shaohao
        };
        auto it = kKo.find(en);
        return it != kKo.end() ? std::string(it->second) : en;
    }

    std::string LocalizeRepLevel(std::string const& en)
    {
        if (sWorld->GetDefaultDbcLocale() != LOCALE_koKR) return en;
        static std::map<std::string, char const*> const kKo = {
            { "honored", "\xEC\x9A\xB0\xED\x98\xB8\xEC\xA0\x81" }, // honored
            { "revered", "\xEB\xA7\xA4\xEC\x9A\xB0\x20\xEC\x9A\xB0\xED\x98\xB8\xEC\xA0\x81" }, // revered
            { "exalted", "\xED\x99\x95\xEA\xB3\xA0\xED\x95\x9C\x20\xEB\x8F\x99\xEB\xA7\xB9" }, // exalted
        };
        auto it = kKo.find(en);
        return it != kKo.end() ? std::string(it->second) : en;
    }

    std::string LocalizeInstanceName(std::string const& en)
    {
        if (sWorld->GetDefaultDbcLocale() != LOCALE_koKR) return en;
        static std::map<std::string, char const*> const kKo = {
            { "Ragefire Chasm", "\xEC\x84\xB1\xEB\x82\x9C\xEB\xB6\x88\xEA\xB8\xB8\x20\xED\x98\x91\xEA\xB3\xA1" }, // Ragefire Chasm
            { "Deadmines", "\xEC\xA3\xBD\xEC\x9D\x8C\xEC\x9D\x98\x20\xED\x8F\x90\xEA\xB4\x91" }, // Deadmines
            { "Wailing Caverns", "\xED\x86\xB5\xEA\xB3\xA1\xEC\x9D\x98\x20\xEB\x8F\x99\xEA\xB5\xB4" }, // Wailing Caverns
            { "Shadowfang Keep", "\xEA\xB7\xB8\xEB\xA6\xBC\xEC\x9E\x90\xEC\x86\xA1\xEA\xB3\xB3\xEB\x8B\x88\x20\xEC\x84\xB1\xEC\xB1\x84" }, // Shadowfang Keep
            { "Blackfathom Deeps", "\xEA\xB2\x80\xEC\x9D\x80\xEC\x8B\xAC\xEC\x97\xB0\x20\xEB\x82\x98\xEB\x9D\xBD" }, // Blackfathom Deeps
            { "Stockade", "\xEC\x8A\xA4\xED\x86\xB0\xEC\x9C\x88\xEB\x93\x9C\x20\xEC\xA7\x80\xED\x95\x98\xEA\xB0\x90\xEC\x98\xA5" }, // Stockade
            { "Gnomeregan", "\xEB\x86\x88\xEB\xA6\xAC\xEA\xB1\xB4" }, // Gnomeregan
            { "Razorfen Kraul", "\xEA\xB0\x80\xEC\x8B\x9C\xEB\x8D\xA9\xEA\xB5\xB4\x20\xEC\x9A\xB0\xEB\xA6\xAC" }, // Razorfen Kraul
            { "Maraudon", "\xEB\xA7\x88\xEB\x9D\xBC\xEC\x9A\xB0\xEB\x8F\x88" }, // Maraudon
            { "Scarlet Monestery", "\xEB\xB6\x89\xEC\x9D\x80\xEC\x8B\xAD\xEC\x9E\x90\xEA\xB5\xB0\x20\xEC\x88\x98\xEB\x8F\x84\xEC\x9B\x90" }, // Scarlet Monestery
            { "Uldaman", "\xEC\x9A\xB8\xEB\x8B\xA4\xEB\xA7\x8C" }, // Uldaman
            { "Dire Maul", "\xED\x98\x88\xED\x88\xAC\xEC\x9D\x98\x20\xEC\xA0\x84\xEC\x9E\xA5" }, // Dire Maul
            { "Scholomance", "\xEC\x8A\xA4\xEC\xB9\xBC\xEB\xA1\x9C\xEB\xA7\xA8\xEC\x8A\xA4" }, // Scholomance
            { "Razorfen Downs", "\xEA\xB0\x80\xEC\x8B\x9C\xEB\x8D\xA9\xEA\xB5\xB4\x20\xEA\xB5\xAC\xEB\xA6\x89" }, // Razorfen Downs
            { "Strathholme", "\xEC\x8A\xA4\xED\x8A\xB8\xEB\x9D\xBC\xEC\x86\x94\xEB\xA6\x84" }, // Strathholme
            { "Zul'Farrak", "\xEC\xA4\x84\xED\x8C\x8C\xEB\x9D\xBD" }, // Zul'Farrak
            { "Blackrock Depths", "\xEA\xB2\x80\xEC\x9D\x80\xEB\xB0\x94\xEC\x9C\x84\x20\xEB\x82\x98\xEB\x9D\xBD" }, // Blackrock Depths
            { "Temple of Atal'Hakkar", "\xEC\x95\x84\xED\x83\x88\xED\x95\x99\xEC\xB9\xB4\xEB\xA5\xB4\x20\xEC\x8B\xA0\xEC\xA0\x84" }, // Temple of Atal'Hakkar
            { "Lower Blackrock Spire", "\xEA\xB2\x80\xEC\x9D\x80\xEB\xB0\x94\xEC\x9C\x84\x20\xEC\xB2\xA8\xED\x83\x91\x20\xED\x95\x98\xEC\xB8\xB5" }, // Lower Blackrock Spire
            { "Hellfire Citidel", "\xEC\xA7\x80\xEC\x98\xA5\xEB\xB6\x88\x20\xEC\x84\xB1\xEC\xB1\x84" }, // Hellfire Citidel
            { "Coilfang Reservoir", "\xEA\xB0\x88\xED\x80\xB4\xEC\x86\xA1\xEA\xB3\xB3\xEB\x8B\x88\x20\xEC\xA0\x80\xEC\x88\x98\xEC\xA7\x80" }, // Coilfang Reservoir
            { "Auchindoun", "\xEC\x95\x84\xED\x82\xA8\xEB\x91\x94" }, // Auchindoun
            { "Cavens of Time", "\xEC\x8B\x9C\xEA\xB0\x84\xEC\x9D\x98\x20\xEB\x8F\x99\xEA\xB5\xB4" }, // Cavens of Time
            { "Tempest Keep", "\xED\x8F\xAD\xED\x92\x8D\xEC\x9A\xB0\x20\xEC\x9A\x94\xEC\x83\x88" }, // Tempest Keep
            { "Magister's Terrace", "\xEB\xA7\x88\xEB\xB2\x95\xED\x95\x99\xEC\x9E\x90\xEC\x9D\x98\x20\xEC\xA0\x95\xEC\x9B\x90" }, // Magister's Terrace
            { "Utgarde Keep", "\xEC\x9A\xB0\xED\x8A\xB8\xEA\xB0\x80\xEB\x93\x9C\x20\xEC\x84\xB1\xEC\xB1\x84" }, // Utgarde Keep
            { "The Nexus", "\xEB\xA7\x88\xEB\xA0\xA5\xEC\x9D\x98\x20\xED\x83\x91" }, // The Nexus
            { "Ahn'kahet: The Old Kingdom", "\xEC\x95\x88\xEC\xB9\xB4\xED\x97\xA4\xED\x8A\xB8\x3A\x20\xEA\xB3\xA0\xEB\x8C\x80\x20\xEC\x99\x95\xEA\xB5\xAD" }, // Ahn'kahet: The Old Kingdom
            { "Azjol-Nerub", "\xEC\x95\x84\xEC\xA1\xB8\xEB\x84\xA4\xEB\xA3\xB9" }, // Azjol-Nerub
            { "Drak'Tharon Keep", "\xEB\x93\x9C\xEB\x9D\xBD\xED\x83\x80\xEB\xA1\xA0\x20\xEC\x84\xB1\xEC\xB1\x84" }, // Drak'Tharon Keep
            { "Violet Hold", "\xEB\xB3\xB4\xEB\x9E\x8F\xEB\xB9\x9B\x20\xEC\x9A\x94\xEC\x83\x88" }, // Violet Hold
            { "Gundrak", "\xEA\xB5\xB0\xEB\x93\x9C\xEB\x9D\xBD" }, // Gundrak
            { "Halls of Stone", "\xEB\x8F\x8C\xEC\x9D\x98\x20\xEC\xA0\x84\xEB\x8B\xB9" }, // Halls of Stone
            { "Halls of Lightning", "\xEB\xB2\x88\xEA\xB0\x9C\xEC\x9D\x98\x20\xEC\xA0\x84\xEB\x8B\xB9" }, // Halls of Lightning
            { "Oculus", "\xEB\xA7\x88\xEB\xA0\xA5\xEC\x9D\x98\x20\xEB\x88\x88" }, // Oculus
            { "Utgarde Pinnacle", "\xEC\x9A\xB0\xED\x8A\xB8\xEA\xB0\x80\xEB\x93\x9C\x20\xEC\xB2\xA8\xED\x83\x91" }, // Utgarde Pinnacle
            { "Trial of the Champion", "\xEC\x9A\xA9\xEC\x82\xAC\xEC\x9D\x98\x20\xEC\x8B\x9C\xED\x97\x98\xEC\x9E\xA5" }, // Trial of the Champion
            { "Forge of Souls", "\xEC\x98\x81\xED\x98\xBC\xEC\x9D\x98\x20\xEC\xA0\x9C\xEB\xA0\xA8\xEC\x86\x8C" }, // Forge of Souls
            { "Pit of Saron", "\xEC\x82\xAC\xEB\xA1\xA0\xEC\x9D\x98\x20\xEA\xB5\xAC\xEB\x8D\xA9\xEC\x9D\xB4" }, // Pit of Saron
            { "Halls of Reflection", "\xED\x88\xAC\xEC\x98\x81\xEC\x9D\x98\x20\xEC\xA0\x84\xEB\x8B\xB9" }, // Halls of Reflection
            { "Temple of the Jade Serpent", "\xEC\x98\xA5\xEB\xA3\xA1\xEC\x82\xAC" }, // Temple of the Jade Serpent
            { "Stormstout Brewery", "\xEC\x8A\xA4\xED\x86\xB0\xEC\x8A\xA4\xED\x83\x80\xEC\x9A\xB0\xED\x8A\xB8\x20\xEC\x96\x91\xEC\xA1\xB0\xEC\x9E\xA5" }, // Stormstout Brewery
            { "Shado-Pan Monastery", "\xEC\x9D\x8C\xEC\x98\x81\xED\x8C\x8C\x20\xEC\x88\x98\xEB\x8F\x84\xEC\x9B\x90" }, // Shado-Pan Monastery
            { "Mogu'shan Palace", "\xEB\xAA\xA8\xEA\xB5\xAC\xEC\x83\xA8\x20\xEA\xB6\x81\xEC\xA0\x84" }, // Mogu'shan Palace
            { "Gate of the Setting Sun", "\xEC\x84\x9D\xEC\x96\x91\xEB\xAC\xB8" }, // Gate of the Setting Sun
            { "Siege of Niuzao Temple", "\xEB\x8B\x88\xEC\x9A\xB0\xEC\xA7\x9C\xEC\x98\xA4\x20\xEC\x82\xAC\xEC\x9B\x90\x20\xEA\xB3\xB5\xEC\x84\xB1\xEC\xA0\x84\xED\x88\xAC" }, // Siege of Niuzao Temple
            { "Scarlet Halls", "\xEB\xB6\x89\xEC\x9D\x80\xEC\x8B\xAD\xEC\x9E\x90\xEA\xB5\xB0\x20\xEC\xA0\x84\xEB\x8B\xB9" }, // Scarlet Halls
            { "Scarlet Monastery (Heroic)", "\xEB\xB6\x89\xEC\x9D\x80\xEC\x8B\xAD\xEC\x9E\x90\xEA\xB5\xB0\x20\xEC\x88\x98\xEB\x8F\x84\xEC\x9B\x90\x20\x28\xEC\x98\x81\xEC\x9B\x85\x29" }, // Scarlet Monastery (Heroic)
        };
        auto it = kKo.find(en);
        return it != kKo.end() ? std::string(it->second) : en;
    }


    time_t GetLastSaid(Player* bot)
    {
        std::lock_guard<std::mutex> guard(lastSaidLock);
        auto itr = lastSaidSuggest.find(bot->GetGUID().GetRawValue());
        // LastSaidValue.h:18 default
        return itr != lastSaidSuggest.end() ? itr->second : time(nullptr) - 120;
    }

    void SetLastSaid(Player* bot, time_t value)
    {
        std::lock_guard<std::mutex> guard(lastSaidLock);
        lastSaidSuggest[bot->GetGUID().GetRawValue()] = value;
    }

    // AC PlayerbotAIConfig.cpp:299
    bool RandomBotSuggestDungeons()
    {
        static bool const v = sConfigMgr->GetBoolDefault("AiPlayerbot.RandomBotSuggestDungeons", true);
        return v;
    }

    // AC RandomPlayerbotMgr::GetSellMultiplier; see TradeStatusAction.cpp:140 for the 5.4.8 form.
    double SellMultiplier(Player* bot)
    {
        uint32 value = sRandomPlayerbotMgr->GetValue(bot, "sellmultiplier");
        if (!value)
        {
            value = urand(80, 250);
            sRandomPlayerbotMgr->SetValue(bot, "sellmultiplier", value);
        }

        return (double)value / 100.0;
    }
}

std::map<std::string, uint8> SuggestDungeonAction::instances;
std::map<std::string, uint8> SuggestWhatToDoAction::factions;

// AC SuggestWhatToDoAction.cpp:36-45
SuggestWhatToDoAction::SuggestWhatToDoAction(PlayerbotAI* botAI, std::string const name)
    : InventoryAction{botAI, name}
{
    suggestions.push_back(std::bind(&SuggestWhatToDoAction::specificQuest, this));
    suggestions.push_back(std::bind(&SuggestWhatToDoAction::grindReputation, this));
    suggestions.push_back(std::bind(&SuggestWhatToDoAction::something, this));
    suggestions.push_back(std::bind(&SuggestWhatToDoAction::grindMaterials, this));
    suggestions.push_back(std::bind(&SuggestWhatToDoAction::somethingToxic, this));
    suggestions.push_back(std::bind(&SuggestWhatToDoAction::toxicLinks, this));
}

// AC SuggestWhatToDoAction.cpp:47-55
bool SuggestWhatToDoAction::isUseful()
{
    if (!sRandomPlayerbotMgr->IsRandomBot(bot) || bot->GetGroup() || bot->GetInstanceId() || bot->GetBattleground())
        return false;

    time_t lastSaid = GetLastSaid(bot);
    return (time(0) - lastSaid) > 30;
}

// AC SuggestWhatToDoAction.cpp:57-67
bool SuggestWhatToDoAction::Execute(Event /*event*/)
{
    uint32 index = rand() % suggestions.size();
    auto fnct_ptr = suggestions[index];
    fnct_ptr();

    SetLastSaid(bot, time(nullptr) + urand(1, 60));

    return true;
}

// AC SuggestWhatToDoAction.cpp:69-86
std::vector<uint32> SuggestWhatToDoAction::GetIncompletedQuests()
{
    std::vector<uint32> result;

    for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
    {
        uint32 questId = bot->GetQuestSlotQuestId(slot);
        if (!questId)
            continue;

        QuestStatus status = bot->GetQuestStatus(questId);
        if (status == QUEST_STATUS_INCOMPLETE || status == QUEST_STATUS_NONE)
            result.push_back(questId);
    }

    return result;
}

// AC SuggestWhatToDoAction.cpp:88-95
void SuggestWhatToDoAction::specificQuest()
{
    std::vector<uint32> quests = GetIncompletedQuests();
    if (quests.empty())
        return;

    BroadcastHelper::BroadcastSuggestQuest(botAI, quests, bot);
}

// AC SuggestWhatToDoAction.cpp:97-139: the whole body is commented out in AC (ahbot category lookup), so
// this is an intentional no-op here too.
void SuggestWhatToDoAction::grindMaterials()
{
}

// AC SuggestWhatToDoAction.cpp:141-192
void SuggestWhatToDoAction::grindReputation()
{
    if (factions.empty())
    {
        factions["Argent Dawn"] = 60;
        factions["Bloodsail Buccaneers"] = 40;
        factions["Brood of Nozdormu"] = 60;
        factions["Cenarion Circle"] = 55;
        factions["Darkmoon Faire"] = 20;
        factions["Hydraxian Waterlords"] = 60;
        factions["Ravenholdt"] = 20;
        factions["Thorium Brotherhood"] = 40;
        factions["Timbermaw Hold"] = 50;
        factions["Wintersaber Trainers"] = 50;
        factions["Booty Bay"] = 30;
        factions["Everlook"] = 40;
        factions["Gadgetzan"] = 50;
        factions["Ratchet"] = 20;

        factions["Ashtongue Deathsworn"] = 70;
        factions["Cenarion Expedition"] = 62;
        factions["The Consortium"] = 65;
        factions["Honor Hold"] = 66;
        factions["Keepers of Time"] = 68;
        factions["Netherwing"] = 65;
        factions["Ogri'la"] = 65;
        factions["The Scale of the Sands"] = 65;
        factions["Sporeggar"] = 65;
        factions["Tranquillien"] = 10;
        factions["The Violet Eye"] = 70;

        factions["Argent Crusade"] = 75;
        factions["Ashen Verdict"] = 75;
        factions["The Kalu'ak"] = 72;
        factions["Kirin Tor"] = 75;
        factions["Knights of the Ebon Blade"] = 77;
        factions["The Sons of Hodir"] = 78;
        factions["The Wyrmrest Accord"] = 77;

        factions["The Golden Lotus"] = 85;
        factions["Shado-Pan"] = 87;
        factions["The Klaxxi"] = 89;
        factions["Order of the Cloud Serpent"] = 85;
        factions["The August Celestials"] = 90;
        factions["The Tillers"] = 85;
        factions["The Lorewalkers"] = 85;
        factions["The Anglers"] = 85;
        factions["Dominance Offensive"] = 90;
        factions["Operation: Shieldwall"] = 90;
        factions["Kirin Tor Offensive"] = 90;
        factions["Sunreaver Onslaught"] = 90;
        factions["Emperor Shaohao"] = 90;
    }

    std::vector<std::string> levels;
    levels.push_back(LocalizeRepLevel("honored"));
    levels.push_back(LocalizeRepLevel("revered"));
    levels.push_back(LocalizeRepLevel("exalted"));

    std::vector<std::string> allowedFactions;
    for (auto it : factions)
    {
        if ((int)bot->GetLevel() >= it.second)
            allowedFactions.push_back(LocalizeFactionName(it.first));
    }

    if (allowedFactions.empty())
        return;

    BroadcastHelper::BroadcastSuggestGrindReputation(botAI, levels, allowedFactions, bot);
}

// AC SuggestWhatToDoAction.cpp:194-212
void SuggestWhatToDoAction::something()
{
    BroadcastHelper::BroadcastSuggestSomething(botAI, bot);
}

void SuggestWhatToDoAction::somethingToxic()
{
    BroadcastHelper::BroadcastSuggestSomethingToxic(botAI, bot);
}

void SuggestWhatToDoAction::toxicLinks()
{
    BroadcastHelper::BroadcastSuggestToxicLinks(botAI, bot);
}

void SuggestWhatToDoAction::thunderfury()
{
    BroadcastHelper::BroadcastSuggestThunderfury(botAI, bot);
}

namespace
{
    // AC SuggestWhatToDoAction.cpp:214-245
    class FindTradeItemsVisitor : public IterateItemsVisitor
    {
    public:
        FindTradeItemsVisitor(uint32 quality) : IterateItemsVisitor(), quality(quality) {}

        bool Visit(Item* item) override
        {
            ItemTemplate const* proto = item->GetTemplate();
            if (proto->Quality != quality)
                return true;

            if (proto->Class == ITEM_CLASS_TRADE_GOODS && proto->Bonding == BIND_NONE)
            {
                if (proto->Quality == ITEM_QUALITY_NORMAL && item->GetCount() > 1 &&
                    item->GetCount() == item->GetMaxStackCount())
                    stacks.push_back(proto->ItemId);

                items.push_back(proto->ItemId);
                count[proto->ItemId] += item->GetCount();
            }

            return true;
        }

        std::map<uint32, uint32> count;
        std::vector<uint32> stacks;
        std::vector<uint32> items;

    private:
        uint32 quality;
    };
}

// AC SuggestWhatToDoAction.cpp:247-249
SuggestDungeonAction::SuggestDungeonAction(PlayerbotAI* botAI) : SuggestWhatToDoAction(botAI, "suggest dungeon") {}

// AC SuggestWhatToDoAction.cpp:251-312
bool SuggestDungeonAction::Execute(Event /*event*/)
{
    // TODO (AC): use PlayerbotDungeonRepository::instance()

    if (!RandomBotSuggestDungeons() || bot->GetGroup())
        return false;

    if (instances.empty())
    {
        instances["Ragefire Chasm"] = 15;
        instances["Deadmines"] = 18;
        instances["Wailing Caverns"] = 18;
        instances["Shadowfang Keep"] = 25;
        instances["Blackfathom Deeps"] = 20;
        instances["Stockade"] = 20;
        instances["Gnomeregan"] = 35;
        instances["Razorfen Kraul"] = 35;
        instances["Maraudon"] = 50;
        instances["Scarlet Monestery"] = 40;
        instances["Uldaman"] = 45;
        instances["Dire Maul"] = 58;
        instances["Scholomance"] = 59;
        instances["Razorfen Downs"] = 40;
        instances["Strathholme"] = 59;
        instances["Zul'Farrak"] = 45;
        instances["Blackrock Depths"] = 55;
        instances["Temple of Atal'Hakkar"] = 55;
        instances["Lower Blackrock Spire"] = 57;

        instances["Hellfire Citidel"] = 65;
        instances["Coilfang Reservoir"] = 65;
        instances["Auchindoun"] = 65;
        instances["Cavens of Time"] = 68;
        instances["Tempest Keep"] = 69;
        instances["Magister's Terrace"] = 70;

        instances["Utgarde Keep"] = 75;
        instances["The Nexus"] = 75;
        instances["Ahn'kahet: The Old Kingdom"] = 75;
        instances["Azjol-Nerub"] = 75;
        instances["Drak'Tharon Keep"] = 75;
        instances["Violet Hold"] = 80;
        instances["Gundrak"] = 77;
        instances["Halls of Stone"] = 77;
        instances["Halls of Lightning"] = 77;
        instances["Oculus"] = 77;
        instances["Utgarde Pinnacle"] = 77;
        instances["Trial of the Champion"] = 80;
        instances["Forge of Souls"] = 80;
        instances["Pit of Saron"] = 80;
        instances["Halls of Reflection"] = 80;

        instances["Temple of the Jade Serpent"] = 85;
        instances["Stormstout Brewery"] = 85;
        instances["Shado-Pan Monastery"] = 87;
        instances["Mogu'shan Palace"] = 87;
        instances["Gate of the Setting Sun"] = 88;
        instances["Siege of Niuzao Temple"] = 88;
        instances["Scarlet Halls"] = 90;
        instances["Scarlet Monastery (Heroic)"] = 90;
    }

    std::vector<std::string> allowedInstances;
    for (auto it : instances)
    {
        if (bot->GetLevel() >= it.second)
            allowedInstances.push_back(LocalizeInstanceName(it.first));
    }

    if (allowedInstances.empty())
        return false;

    BroadcastHelper::BroadcastSuggestInstance(botAI, allowedInstances, bot);
    return true;
}

// AC SuggestWhatToDoAction.cpp:314-316
SuggestTradeAction::SuggestTradeAction(PlayerbotAI* botAI) : SuggestWhatToDoAction(botAI, "suggest trade") {}

// AC SuggestWhatToDoAction.cpp:318-368
bool SuggestTradeAction::Execute(Event /*event*/)
{
    uint32 quality = urand(0, 100);
    if (quality > 95)
        quality = ITEM_QUALITY_LEGENDARY;
    else if (quality > 90)
        quality = ITEM_QUALITY_EPIC;
    else if (quality > 75)
        quality = ITEM_QUALITY_RARE;
    else if (quality > 50)
        quality = ITEM_QUALITY_UNCOMMON;
    else
        quality = ITEM_QUALITY_NORMAL;

    uint32 item = 0, count = 0;
    while (quality-- > ITEM_QUALITY_POOR)
    {
        FindTradeItemsVisitor visitor(quality);
        IterateItems(&visitor);
        if (!visitor.stacks.empty())
        {
            uint32 index = urand(0, visitor.stacks.size() - 1);
            item = visitor.stacks[index];
        }

        if (!item)
        {
            if (!visitor.items.empty())
            {
                uint32 index = urand(0, visitor.items.size() - 1);
                item = visitor.items[index];
            }
        }

        if (item)
        {
            count = visitor.count[item];
            break;
        }
    }

    if (!item || !count)
        return false;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(item);
    if (!proto)
        return false;

    uint32 price = proto->SellPrice * SellMultiplier(bot) * count;
    if (!price)
        return false;

    BroadcastHelper::BroadcastSuggestSell(botAI, proto, count, price, bot);
    return true;
}
