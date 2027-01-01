/*
 * Custom Item Upgrade & Legacy Legendary Awakening System
 * - 190001: Scroll of Item Upgrade (+1 stage, free of Valor)
 * - 190002: Scroll of Max Item Upgrade (6/6, free of Valor)
 * - 190003: Scroll of Legendary Awakening (Legacy -> ilvl 600 Awakened)
 */

#include "ScriptMgr.h"
#include "Chat.h"
#include "DB2Stores.h"
#include "Item.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "World.h"
#include "WorldSession.h"
#include <sstream>
#include <unordered_map>

namespace
{
    static const std::unordered_map<uint32, uint32> LegacyToAwakenedMap =
    {
        { 17182, 190101 }, // Sulfuras, Hand of Ragnaros
        { 19019, 190102 }, // Thunderfury, Blessed Blade of the Windseeker
        { 22589, 190103 }, // Atiesh (Mage)
        { 22630, 190104 }, // Atiesh (Warlock)
        { 22631, 190105 }, // Atiesh (Priest)
        { 22632, 190106 }, // Atiesh (Druid)
        { 32837, 190107 }, // Warglaive of Azzinoth (Main Hand)
        { 32838, 190108 }, // Warglaive of Azzinoth (Off Hand)
        { 34334, 190109 }, // Thori'dal, the Stars' Fury
        { 46017, 190110 }, // Val'anyr, Hammer of Ancient Kings
        { 49623, 190111 }, // Shadowmourne
        { 71086, 190112 }, // Dragonwrath, Tarecgosa's Rest
        { 77949, 190113 }, // Golad, Twilight of Aspects
        { 77950, 190114 }, // Tiriosh, Nightmare of Ages
    };

    void ReleaseItemUseLock(Player* player, uint32 spellId)
    {
        if (!player || !spellId)
            return;

        if (SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId))
            Spell::SendCastResult(player, spellInfo, 0, SPELL_FAILED_DONT_REPORT);
    }

    std::string BuildItemLink(Player* player, Item const* item, uint32 overrideEntry = 0)
    {
        uint32 entry = overrideEntry ? overrideEntry : item->GetEntry();
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
        if (!proto)
            return "";

        std::string name = proto->Name1;
        int32 locale = player->GetSession()->GetSessionDbLocaleIndex();
        if (locale >= 0)
            if (ItemLocale const* loc = sObjectMgr->GetItemLocale(entry))
                ObjectMgr::GetLocaleStringOld(loc->Name, locale, name);

        uint32 color = proto->Quality < MAX_ITEM_QUALITY ? ItemQualityColors[proto->Quality] : 0xffffffff;
        std::ostringstream oss;
        oss << "|c" << std::hex << color << "|Hitem:" << std::dec << entry << ":0:0:0:0:0:0:0:"
            << uint32(player->GetLevel()) << ":0:0:0|h[" << name << "]|h|r";
        return oss.str();
    }

    uint32 GetUpgradeStepIndex(uint32 upgradeId, uint32 baseUpgradeId)
    {
        ItemUpgradeEntry const* cur = sItemUpgradeStore.LookupEntry(baseUpgradeId);
        uint32 step = 0;
        while (cur && step < 32)
        {
            if (cur->ID == upgradeId)
                return step;
            cur = GetNextItemUpgradeEntry(cur->ID);
            ++step;
        }
        return 0;
    }

    bool CanUseScrollNow(Player* player, uint32 scrollSpellId)
    {
        if (player->IsInCombat() || player->InArena() || player->InBattleground())
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\x9e\xa5\xeb\xb9\x84 \xea\xb0\x95\xed\x99\x94]|r \xec\xa0\x84\xed\x88\xac \xec\xa4\x91\xec\x9d\xb4\xea\xb1\xb0\xeb\x82\x98 \xec\xa0\x84\xec\x9e\xa5/\xed\x88\xac\xea\xb8\xb0\xec\x9e\xa5\xec\x97\x90\xec\x84\x9c\xeb\x8a\x94 \xec\x82\xac\xec\x9a\xa9\xed\x95\xa0 \xec\x88\x98 \xec\x97\x86\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4.");
            ReleaseItemUseLock(player, scrollSpellId);
            return false;
        }
        return true;
    }

    Item* ValidateTargetItem(Player* player, Item* scrollItem, uint32 scrollSpellId, SpellCastTargets const& targets)
    {
        Item* target = targets.GetItemTarget();
        if (!target)
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\x9e\xa5\xeb\xb9\x84 \xea\xb0\x95\xed\x99\x94]|r \xea\xb0\x95\xed\x99\x94\xed\x95\xa0 \xec\x9e\xa5\xeb\xb9\x84\xeb\xa5\xbc \xec\x84\xa0\xed\x83\x9d\xed\x95\xb4 \xec\xa3\xbc\xec\x84\xb8\xec\x9a\x94.");
            ReleaseItemUseLock(player, scrollSpellId);
            return nullptr;
        }

        if (target == scrollItem || player->GetItemByGuid(target->GetGUID()) != target)
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\x9e\xa5\xeb\xb9\x84 \xea\xb0\x95\xed\x99\x94]|r \xeb\xb3\xb4\xec\x9c\xa0 \xec\xa4\x91\xec\x9d\xb8 \xec\x9c\xa0\xed\x9a\xa8\xed\x95\x9c \xec\x9e\xa5\xeb\xb9\x84\xeb\xa7\x8c \xec\x84\xa0\xed\x83\x9d\xed\x95\xa0 \xec\x88\x98 \xec\x9e\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4.");
            ReleaseItemUseLock(player, scrollSpellId);
            return nullptr;
        }

        return target;
    }

    void ApplyCustomItemUpgrade(Player* player, Item* targetItem, ItemUpgradeEntry const* nextEntry)
    {
        if (targetItem->IsEquipped() && !targetItem->IsBroken())
        {
            player->_ApplyItemBonuses(targetItem, targetItem->GetSlot(), false);
            player->ApplyItemEquipSpell(targetItem, false);
            player->ApplyEnchantment(targetItem, false);
        }

        targetItem->SetDynamicModifier(ITEM_MODIFIER_INDEX_UPGRADE, nextEntry->ID, player);
        targetItem->OverrideItemLevel(player->GetItemLevel(targetItem));
        targetItem->SetState(ITEM_CHANGED, player);

        if (targetItem->IsEquipped() && !targetItem->IsBroken())
        {
            player->_ApplyItemBonuses(targetItem, targetItem->GetSlot(), true);
            player->ApplyItemEquipSpell(targetItem, true);
            player->ApplyEnchantment(targetItem, true);
        }

        targetItem->ClearSoulboundTradeable(player);
        player->GetSession()->SendItemUpgradeResult(true);
    }

    bool HandleUpgradeScrollUse(Player* player, Item* scrollItem, SpellCastTargets const& targets, bool toMax)
    {
        uint32 scrollSpellId = scrollItem->GetTemplate()->Spells[0].SpellId;

        if (!CanUseScrollNow(player, scrollSpellId))
            return true;

        Item* target = ValidateTargetItem(player, scrollItem, scrollSpellId, targets);
        if (!target)
            return true;

        uint32 baseUpgradeId = GetUpgradeId(target->GetEntry());
        if (!baseUpgradeId || !sItemUpgradeStore.LookupEntry(baseUpgradeId))
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\x9e\xa5\xeb\xb9\x84 \xea\xb0\x95\xed\x99\x94]|r \xec\x97\x85\xea\xb7\xb8\xeb\xa0\x88\xec\x9d\xb4\xeb\x93\x9c\xed\x95\xa0 \xec\x88\x98 \xec\x97\x86\xeb\x8a\x94 \xec\x95\x84\xec\x9d\xb4\xed\x85\x9c\xec\x9e\x85\xeb\x8b\x88\xeb\x8b\xa4. (\xea\xb3\xa0\xea\xb8\x89 \xec\x9d\xb4\xec\x83\x81 \xec\xb0\xa9\xec\x9a\xa9 \xec\x9e\xa5\xeb\xb9\x84 \xec\xa0\x84\xec\x9a\xa9, \xea\xb3\x84\xec\x8a\xb9\xed\x92\x88/\xec\x85\x94\xec\xb8\xa0/\xed\x9c\x98\xec\x9e\xa5 \xec\xa0\x9c\xec\x99\xb8)");
            ReleaseItemUseLock(player, scrollSpellId);
            return true;
        }

        uint32 curUpgradeId = target->GetDynamicUInt32Value(ITEM_DYNAMIC_MODIFIERS, ITEM_MODIFIER_INDEX_UPGRADE);
        if (!curUpgradeId)
            curUpgradeId = baseUpgradeId;
        else if (sWorld->getBoolConfig(CONFIG_CUSTOM_ITEM_UPGRADE_ALL_ENABLE))
            curUpgradeId = MapUpgradeIdToCustomPath(curUpgradeId, baseUpgradeId);

        ItemUpgradeEntry const* targetEntry = toMax
            ? GetMaxItemUpgradeEntry(curUpgradeId)
            : GetNextItemUpgradeEntry(curUpgradeId);

        if (!targetEntry || targetEntry->ID == curUpgradeId)
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffffff00[\xec\x9e\xa5\xeb\xb9\x84 \xea\xb0\x95\xed\x99\x94]|r \xec\x9d\xb4\xeb\xaf\xb8 \xec\xb5\x9c\xeb\x8c\x80 \xec\x97\x85\xea\xb7\xb8\xeb\xa0\x88\xec\x9d\xb4\xeb\x93\x9c \xeb\x8b\xa8\xea\xb3\x84\xec\x97\x90 \xeb\x8f\x84\xeb\x8b\xac\xed\x95\x9c \xec\x9e\xa5\xeb\xb9\x84\xec\x9e\x85\xeb\x8b\x88\xeb\x8b\xa4.");
            ReleaseItemUseLock(player, scrollSpellId);
            return true;
        }

        ApplyCustomItemUpgrade(player, target, targetEntry);

        uint32 consumeCount = 1;
        player->DestroyItemCount(scrollItem, consumeCount, true);
        player->SaveToDB();

        uint32 stepNow = GetUpgradeStepIndex(targetEntry->ID, baseUpgradeId);
        uint32 maxStep = 0;
        if (ItemUpgradeEntry const* maxEntry = GetMaxItemUpgradeEntry(baseUpgradeId))
            maxStep = GetUpgradeStepIndex(maxEntry->ID, baseUpgradeId);

        ChatHandler(player->GetSession()).PSendSysMessage(
            "|cff00ff00[\xec\x9e\xa5\xeb\xb9\x84 \xea\xb0\x95\xed\x99\x94]|r %s \xea\xb0\x95\xed\x99\x94 \xec\x84\xb1\xea\xb3\xb5! (%u/%u \xeb\x8b\xa8\xea\xb3\x84, \xec\x95\x84\xec\x9d\xb4\xed\x85\x9c \xeb\xa0\x88\xeb\xb2\xa8 +%u)",
            BuildItemLink(player, target).c_str(),
            stepNow,
            maxStep,
            targetEntry->ItemLevelBonus);

        ReleaseItemUseLock(player, scrollSpellId);
        return true;
    }
}

class item_scroll_upgrade_1 : public ItemScript
{
public:
    item_scroll_upgrade_1() : ItemScript("item_scroll_upgrade_1") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& targets) override
    {
        return HandleUpgradeScrollUse(player, item, targets, false);
    }
};

class item_scroll_upgrade_max : public ItemScript
{
public:
    item_scroll_upgrade_max() : ItemScript("item_scroll_upgrade_max") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& targets) override
    {
        return HandleUpgradeScrollUse(player, item, targets, true);
    }
};

class item_scroll_awaken_legendary : public ItemScript
{
public:
    item_scroll_awaken_legendary() : ItemScript("item_scroll_awaken_legendary") { }

    bool OnUse(Player* player, Item* item, SpellCastTargets const& targets) override
    {
        uint32 scrollSpellId = item->GetTemplate()->Spells[0].SpellId;

        if (!CanUseScrollNow(player, scrollSpellId))
            return true;

        Item* target = ValidateTargetItem(player, item, scrollSpellId, targets);
        if (!target)
            return true;

        auto itr = LegacyToAwakenedMap.find(target->GetEntry());
        if (itr == LegacyToAwakenedMap.end())
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\xa0\x84\xec\x84\xa4 \xea\xb0\x81\xec\x84\xb1]|r \xea\xb0\x81\xec\x84\xb1 \xea\xb0\x80\xeb\x8a\xa5\xed\x95\x9c \xea\xb5\xac\xec\x9e\x91 \xec\xa0\x84\xec\x84\xa4 \xeb\xac\xb4\xea\xb8\xb0\xea\xb0\x80 \xec\x95\x84\xeb\x8b\x99\xeb\x8b\x88\xeb\x8b\xa4.");
            ReleaseItemUseLock(player, scrollSpellId);
            return true;
        }

        uint32 awakenedEntry = itr->second;
        if (!sObjectMgr->GetItemTemplate(awakenedEntry))
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\xa0\x84\xec\x84\xa4 \xea\xb0\x81\xec\x84\xb1]|r \xea\xb0\x81\xec\x84\xb1 \xec\x95\x84\xec\x9d\xb4\xed\x85\x9c \xec\xa0\x95\xeb\xb3\xb4\xeb\xa5\xbc \xec\xb0\xbe\xec\x9d\x84 \xec\x88\x98 \xec\x97\x86\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4.");
            ReleaseItemUseLock(player, scrollSpellId);
            return true;
        }

        ItemPosCountVec dest;
        InventoryResult msg = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, dest, awakenedEntry, 1);
        if (msg != EQUIP_ERR_OK)
        {
            player->SendEquipError(msg, nullptr, nullptr, awakenedEntry);
            ReleaseItemUseLock(player, scrollSpellId);
            return true;
        }

        std::string oldLink = BuildItemLink(player, target);

        Item* newItem = player->StoreNewItem(dest, awakenedEntry, true);
        if (!newItem)
        {
            ChatHandler(player->GetSession()).SendSysMessage("|cffff4040[\xec\xa0\x84\xec\x84\xa4 \xea\xb0\x81\xec\x84\xb1]|r \xea\xb0\x81\xec\x84\xb1 \xec\x95\x84\xec\x9d\xb4\xed\x85\x9c \xec\x83\x9d\xec\x84\xb1\xec\x97\x90 \xec\x8b\xa4\xed\x8c\xa8\xed\x96\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4.");
            ReleaseItemUseLock(player, scrollSpellId);
            return true;
        }

        // Ensure 0/6 upgrade path is initialized immediately on the newly created item
        if (!newItem->GetDynamicUInt32Value(ITEM_DYNAMIC_MODIFIERS, ITEM_MODIFIER_INDEX_UPGRADE))
            if (uint32 upgradeId = GetUpgradeId(awakenedEntry))
                newItem->SetDynamicModifier(ITEM_MODIFIER_INDEX_UPGRADE, upgradeId, player);

        player->SendNewItem(newItem, 1, true, true);
        player->DestroyItem(target->GetBagSlot(), target->GetSlot(), true);

        uint32 consumeCount = 1;
        player->DestroyItemCount(item, consumeCount, true);
        player->SaveToDB();

        ChatHandler(player->GetSession()).PSendSysMessage(
            "|cffff8000[\xec\xa0\x84\xec\x84\xa4 \xea\xb0\x81\xec\x84\xb1]|r %s -> %s \xea\xb0\x81\xec\x84\xb1 \xec\x99\x84\xeb\xa3\x8c! (\xea\xb8\xb0\xeb\xb3\xb8 ilvl 600, 0/6~6/6 \xec\x97\x85\xea\xb7\xb8\xeb\xa0\x88\xec\x9d\xb4\xeb\x93\x9c \xea\xb0\x80\xeb\x8a\xa5)",
            oldLink.c_str(),
            BuildItemLink(player, newItem, awakenedEntry).c_str());

        ReleaseItemUseLock(player, scrollSpellId);
        return true;
    }
};

void AddSC_custom_item_upgrade()
{
    new item_scroll_upgrade_1();
    new item_scroll_upgrade_max();
    new item_scroll_awaken_legendary();
}
