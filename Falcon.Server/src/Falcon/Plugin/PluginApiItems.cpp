#include "Core/Event/EventBus.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/DyeableItems.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemDurability.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ItemProperties.h"
#include "World/Level/Level.h"
#include "Scripting/Binding/ScriptBlockActions.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Protocol/Types/ItemStack.h"

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace PluginApiHelpers;

namespace {
    const char *const DISPLAY_TAG = "display";
    const char *const NAME_TAG = "Name";
    const char *const LORE_TAG = "Lore";

    bool editable(FalconItem *handle) {
        const ItemStack *stack = PluginApiGuard::writableItem(handle);
        return stack != nullptr && !stack->isAir();
    }

    const Tag *displayOf(const ItemStack &stack) {
        if (!stack.mTag.isCompound())
            return nullptr;
        const Tag *display = stack.mTag.get(DISPLAY_TAG);
        if (display == nullptr || !display->isCompound())
            return nullptr;
        return display;
    }

    Tag &mutableDisplayOf(ItemStack &stack) {
        if (!stack.mTag.isCompound())
            stack.mTag = Tag::ofCompound();
        Tag *display = stack.mTag.get(DISPLAY_TAG);
        if (display == nullptr || !display->isCompound()) {
            stack.mTag.put(DISPLAY_TAG, Tag::ofCompound());
            display = stack.mTag.get(DISPLAY_TAG);
        }
        return *display;
    }

    void removeDisplayKey(ItemStack &stack, const std::string &key) {
        if (displayOf(stack) == nullptr)
            return;

        Tag *display = stack.mTag.get(DISPLAY_TAG);
        display->remove(key);
        if (display->isEmpty())
            stack.mTag.remove(DISPLAY_TAG);
        if (stack.mTag.isEmpty())
            stack.mTag = Tag();
    }

    const Tag *loreOf(const ItemStack &stack) {
        const Tag *display = displayOf(stack);
        if (display == nullptr)
            return nullptr;
        const Tag *lore = display->get(LORE_TAG);
        if (lore == nullptr || !lore->isList() || lore->getListType() != Tag::Type::String)
            return nullptr;
        return lore;
    }

    int32_t itemNetworkId(FalconItem *handle, int32_t *blockNetworkId) {
        if (blockNetworkId != nullptr)
            *blockNetworkId = 0;
        if (handle == nullptr)
            return 0;
        const ItemStack &stack = *item(handle);
        if (stack.isAir() || stack.mDefinition == nullptr)
            return 0;
        if (blockNetworkId != nullptr && stack.mBlockDefinition != nullptr)
            *blockNetworkId = stack.mBlockDefinition->getRuntimeId();
        return stack.mDefinition->getRuntimeId();
    }

    FalconItem *itemCreate(const char *identifier, uint32_t count) {
        if (identifier == nullptr || count == 0)
            return nullptr;

        const auto amount = (int32_t) std::min<uint32_t>(count, 0xFFFF);
        ItemStack stack = owner().createItemStack(identifier, amount);
        if (stack.isAir())
            return nullptr;
        return PluginApiGuard::adopt(new ItemStack(std::move(stack)));
    }

    FalconItem *itemCopy(FalconItem *handle) {
        if (handle == nullptr)
            return nullptr;
        return copyOf(*item(handle));
    }

    // only what the plugin owns: an item an event or a callback lends belongs to the server
    void itemDestroy(FalconItem *handle) {
        if (handle != nullptr && !PluginApiGuard::release(handle))
            PluginApiGuard::refuse("itemDestroy", PluginApiGuard::Refusal::NotOwner);
    }

    int itemIsEmpty(FalconItem *handle) {
        if (handle == nullptr)
            return 1;
        const ItemStack *stack = item(handle);
        return stack->isAir() || stack->mCount <= 0 ? 1 : 0;
    }

    const char *itemIdentifier(FalconItem *handle) {
        if (handle == nullptr || item(handle)->isAir())
            return "minecraft:air";
        return intern(item(handle)->mDefinition->getIdentifier());
    }

    uint32_t itemCount(FalconItem *handle) {
        if (handle == nullptr || item(handle)->isAir() || item(handle)->mCount < 0)
            return 0;
        return (uint32_t) item(handle)->mCount;
    }

    uint32_t itemMaxStackSize(FalconItem *handle) {
        if (itemIsEmpty(handle))
            return 0;
        return (uint32_t) PlayerInventory::getMaxStackSize(*item(handle));
    }

    uint32_t itemMaxDurability(FalconItem *handle) {
        if (itemIsEmpty(handle))
            return 0;
        return (uint32_t) std::max<int32_t>(0, ItemDurability::getMaxDurability(*item(handle)));
    }

    void itemSetCount(FalconItem *handle, uint32_t count) {
        if (!editable(handle))
            return;
        // the wire carries 16 bits of count
        item(handle)->mCount = (int) std::min<uint32_t>(count, 0xFFFF);
    }

    int32_t itemDamage(FalconItem *handle) {
        if (handle == nullptr)
            return 0;
        return item(handle)->mDamage;
    }

    void itemSetDamage(FalconItem *handle, int32_t damage) {
        if (!editable(handle))
            return;
        item(handle)->mDamage = damage < 0 ? 0 : damage;
    }

    const char *itemCustomName(FalconItem *handle) {
        if (handle == nullptr)
            return nullptr;
        const Tag *display = displayOf(*item(handle));
        if (display == nullptr || !display->contains(NAME_TAG, Tag::Type::String))
            return nullptr;
        return hold(display->getString(NAME_TAG));
    }

    void itemSetCustomName(FalconItem *handle, const char *name) {
        if (!editable(handle))
            return;

        ItemStack &stack = *item(handle);
        if (name == nullptr || name[0] == '\0') {
            removeDisplayKey(stack, NAME_TAG);
            return;
        }
        mutableDisplayOf(stack).putString(NAME_TAG, name);
    }

    uint32_t itemLoreCount(FalconItem *handle) {
        if (handle == nullptr)
            return 0;
        const Tag *lore = loreOf(*item(handle));
        return lore == nullptr ? 0 : (uint32_t) lore->getList().size();
    }

    const char *itemLore(FalconItem *handle, uint32_t index) {
        if (handle == nullptr)
            return nullptr;
        const Tag *lore = loreOf(*item(handle));
        if (lore == nullptr || index >= lore->getList().size())
            return nullptr;
        return hold(lore->getList()[index].asString());
    }

    void itemSetLore(FalconItem *handle, const char *const *lines, uint32_t count) {
        if (!editable(handle))
            return;

        ItemStack &stack = *item(handle);
        if (lines == nullptr || count == 0) {
            removeDisplayKey(stack, LORE_TAG);
            return;
        }

        std::vector<Tag> values;
        values.reserve(count);
        for (uint32_t index = 0; index < count; index++)
            values.push_back(Tag::ofString(lines[index] == nullptr ? std::string() : std::string(lines[index])));
        mutableDisplayOf(stack).put(LORE_TAG, Tag::ofList(Tag::Type::String, std::move(values)));
    }

    int32_t itemEnchantmentLevel(FalconItem *handle, uint32_t enchantment) {
        if (handle == nullptr)
            return 0;
        return ItemEnchantments::getLevel(*item(handle), (int32_t) enchantment);
    }

    void itemSetEnchantmentLevel(FalconItem *handle, uint32_t enchantment, int32_t level) {
        if (!editable(handle))
            return;

        ItemStack &stack = *item(handle);
        const int32_t id = (int32_t) enchantment;
        // the tag holds sixteen bits
        level = std::min(level, (int32_t) std::numeric_limits<int16_t>::max());
        std::vector<EnchantmentInstance> enchantments = ItemEnchantments::read(stack);

        bool found = false;
        for (auto it = enchantments.begin(); it != enchantments.end();) {
            if (it->mId != id) {
                ++it;
                continue;
            }
            found = true;
            if (level <= 0) {
                it = enchantments.erase(it);
                continue;
            }
            it->mLevel = level;
            ++it;
        }

        if (!found && level > 0)
            enchantments.push_back(EnchantmentInstance{id, level});
        ItemEnchantments::write(stack, enchantments);
    }

    uint32_t playerInventorySize(FalconPlayer *target) {
        return (uint32_t) player(target)->getInventory().getContainerSize();
    }

    FalconItem *playerInventoryItem(FalconPlayer *target, uint32_t slot) {
        const PlayerInventory &inventory = player(target)->getInventory();
        if (slot >= (uint32_t) inventory.getContainerSize())
            return nullptr;
        return copyOf(inventory.getItem((int) slot));
    }

    void playerSetInventoryItem(FalconPlayer *target, uint32_t slot, FalconItem *handle) {
        ServerPlayer *source = player(target);
        PlayerInventory &inventory = source->getInventory();
        if (slot >= (uint32_t) inventory.getContainerSize())
            return;

        inventory.setItem((int) slot, valueOf(handle));
        source->getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, (int) slot);
        if ((int) slot == inventory.getSelectedSlot())
            InventoryHandler::sendHeldItem(owner(), *source);
    }

    int playerGiveItem(FalconPlayer *target, FalconItem *handle) {
        const ItemStack stack = valueOf(handle);
        if (stack.isAir())
            return 0;

        ServerPlayer *source = player(target);
        std::vector<int> touchedSlots;
        const int remaining = source->getInventory().addItemPartial(stack, touchedSlots);
        for (const int slot: touchedSlots)
            source->getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        return remaining <= 0 ? 1 : 0;
    }

    uint32_t playerSelectedSlot(FalconPlayer *target) {
        return (uint32_t) player(target)->getInventory().getSelectedSlot();
    }

    void playerSetSelectedSlot(FalconPlayer *target, uint32_t slot) {
        if (slot >= (uint32_t) PlayerInventory::HOTBAR_SIZE)
            return;

        InventoryHandler::selectHotbarSlot(owner(), *player(target), (int) slot);
    }

    FalconItem *playerArmorItem(FalconPlayer *target, FalconArmorSlot slot) {
        if (slot >= (uint32_t) PlayerInventory::ARMOR_SIZE)
            return nullptr;
        return copyOf(player(target)->getInventory().getArmor((int) slot));
    }

    void changeArmor(ServerPlayer &source, const auto &change) {
        auto &armorChange = owner().getEventBus().after().mPlayerArmorChange;
        if (!armorChange.hasSubscribers()) {
            change();
            return;
        }

        const PlayerInventory &inventory = source.getInventory();
        const ItemStack before[PlayerInventory::ARMOR_SIZE] = {inventory.getArmor(0), inventory.getArmor(1),
                                                               inventory.getArmor(2), inventory.getArmor(3)};
        change();
        PlayerArmorChangeAfterEvent event(source, before);
        armorChange.emit(event);
    }

    void playerSetArmorItem(FalconPlayer *target, FalconArmorSlot slot, FalconItem *handle) {
        if (slot >= (uint32_t) PlayerInventory::ARMOR_SIZE)
            return;

        ServerPlayer *source = player(target);
        changeArmor(*source, [&] {
            source->getInventory().setArmor((int) slot, valueOf(handle));
            source->getInventoryManager().syncSlot(InventoryManager::InventoryId::Armor, (int) slot);
            InventoryHandler::sendArmorContent(owner(), *source);
        });
    }

    FalconItem *playerOffhandItem(FalconPlayer *target) {
        return copyOf(player(target)->getInventory().getOffhand());
    }

    void playerSetOffhandItem(FalconPlayer *target, FalconItem *handle) {
        ServerPlayer *source = player(target);
        source->getInventory().setOffhand(valueOf(handle));
        source->getInventoryManager().syncSlot(InventoryManager::InventoryId::Offhand, 0);
        InventoryHandler::sendOffhandContent(owner(), *source);
    }

    void playerClearInventory(FalconPlayer *target) {
        ServerPlayer *source = player(target);
        changeArmor(*source, [&] {
            source->getInventory().clear();
            source->getInventoryManager().syncAll();
            InventoryHandler::sendArmorContent(owner(), *source);
            InventoryHandler::sendOffhandContent(owner(), *source);
            InventoryHandler::sendHeldItem(owner(), *source);
        });
    }
}

namespace {
    // an item tag left empty goes, as a fresh stack has none
    void tidyTag(ItemStack &stack) {
        if (stack.mTag.isCompound() && stack.mTag.getKeys().empty())
            stack.mTag = Tag();
    }

    int itemFlag(FalconItem *handle, FalconItemFlag flag) {
        if (handle == nullptr)
            return 0;
        if (flag == FALCON_ITEM_UNBREAKABLE)
            return ItemProperties::isUnbreakable(*item(handle)) ? 1 : 0;
        if (flag == FALCON_ITEM_KEEP_ON_DEATH)
            return ItemProperties::keepsOnDeath(*item(handle)) ? 1 : 0;
        return 0;
    }

    int itemSetFlag(FalconItem *handle, FalconItemFlag flag, int value) {
        if (!editable(handle) || flag > FALCON_ITEM_KEEP_ON_DEATH)
            return 0;
        ItemStack &stack = *item(handle);
        if (flag == FALCON_ITEM_UNBREAKABLE)
            ItemProperties::setUnbreakable(stack.mTag, value != 0);
        else
            ItemProperties::setKeepOnDeath(stack.mTag, value != 0);
        tidyTag(stack);
        return 1;
    }

    FalconItemLock itemLockMode(FalconItem *handle) {
        return handle == nullptr ? FALCON_ITEM_LOCK_NONE : (FalconItemLock) ItemProperties::getLockMode(*item(handle));
    }

    int itemSetLockMode(FalconItem *handle, FalconItemLock mode) {
        if (!editable(handle) || mode > FALCON_ITEM_LOCK_INVENTORY)
            return 0;
        ItemStack &stack = *item(handle);
        ItemProperties::setLockMode(stack.mTag, (ItemLockMode) mode);
        tidyTag(stack);
        return 1;
    }

    std::vector<std::string> *blockListOf(FalconItem *handle, FalconItemBlockList list) {
        if (handle == nullptr || list > FALCON_ITEM_CAN_DESTROY)
            return nullptr;
        return list == FALCON_ITEM_CAN_PLACE_ON ? &item(handle)->mCanPlace : &item(handle)->mCanBreak;
    }

    uint32_t itemBlockListCount(FalconItem *handle, FalconItemBlockList list) {
        const std::vector<std::string> *blocks = blockListOf(handle, list);
        return blocks == nullptr ? 0 : (uint32_t) blocks->size();
    }

    const char *itemBlockListAt(FalconItem *handle, FalconItemBlockList list, uint32_t index) {
        const std::vector<std::string> *blocks = blockListOf(handle, list);
        return blocks == nullptr || index >= blocks->size() ? nullptr : hold((*blocks)[index]);
    }

    // as ItemStack.setCanPlaceOn and setCanDestroy: every name a block type, the namespace optional
    int itemSetBlockList(FalconItem *handle, FalconItemBlockList list, const char *const *blocks, uint32_t count) {
        std::vector<std::string> *target = editable(handle) ? blockListOf(handle, list) : nullptr;
        if (target == nullptr || (blocks == nullptr && count > 0))
            return 0;
        std::vector<std::string> names;
        for (uint32_t index = 0; index < count; ++index) {
            if (blocks[index] == nullptr)
                return 0;
            std::string name(blocks[index]);
            if (name.find(':') == std::string::npos)
                name = "minecraft:" + name;
            if (!ScriptBlockActions::isBlockType(name))
                return 0;
            names.push_back(std::move(name));
        }
        *target = std::move(names);
        return 1;
    }

    int64_t itemDyeColor(FalconItem *handle) {
        if (handle == nullptr || !item(handle)->mTag.isCompound())
            return -1;
        const Tag *color = item(handle)->mTag.get(DyeableItems::TAG_CUSTOM_COLOR);
        return color == nullptr ? -1 : (int64_t) ((uint32_t) color->asInt() & 0xFFFFFFu);
    }

    // the tag keeps the colour as opaque ARGB, as the dyeable component writes it
    int itemSetDyeColor(FalconItem *handle, int64_t color) {
        if (!editable(handle) || color < -1 || color > 0xFFFFFF)
            return 0;
        ItemStack &stack = *item(handle);
        if (stack.mDefinition == nullptr || !DyeableItems::takesColor(stack.mDefinition->getIdentifier()))
            return 0;
        if (color < 0) {
            if (stack.mTag.isCompound())
                stack.mTag.remove(DyeableItems::TAG_CUSTOM_COLOR);
            tidyTag(stack);
            return 1;
        }
        if (!stack.mTag.isCompound())
            stack.mTag = Tag::ofCompound();
        stack.mTag.putInt(DyeableItems::TAG_CUSTOM_COLOR, (int32_t) (0xFF000000u | (uint32_t) color));
        return 1;
    }

    // ItemEnchantableComponent.canAddEnchantment: tried on a copy
    int itemCanEnchant(FalconItem *handle, uint32_t enchantment, int32_t level) {
        const EnchantmentData *data = EnchantmentTable::findById((int32_t) enchantment);
        if (handle == nullptr || item(handle)->isAir() || data == nullptr)
            return 0;
        ItemStack copy = *item(handle);
        return ItemEnchantments::apply(copy, *data, level, nullptr) == EnchantmentApplyResult::Success ? 1 : 0;
    }
}

void PluginServerApi::fillItems(FalconServerApi &api) {
    api.itemFlag = FALCON_API_GUARD(itemFlag);
    api.itemSetFlag = FALCON_API_GUARD(itemSetFlag);
    api.itemLockMode = FALCON_API_GUARD(itemLockMode);
    api.itemSetLockMode = FALCON_API_GUARD(itemSetLockMode);
    api.itemBlockListCount = FALCON_API_GUARD(itemBlockListCount);
    api.itemBlockListAt = FALCON_API_GUARD(itemBlockListAt);
    api.itemSetBlockList = FALCON_API_GUARD(itemSetBlockList);
    api.itemDyeColor = FALCON_API_GUARD_OR(itemDyeColor, (int64_t) -1);
    api.itemSetDyeColor = FALCON_API_GUARD(itemSetDyeColor);
    api.itemCanEnchant = FALCON_API_GUARD(itemCanEnchant);
    api.itemCreate = FALCON_API_GUARD(itemCreate);
    api.itemNetworkId = FALCON_API_GUARD(itemNetworkId);
    api.itemCopy = FALCON_API_GUARD(itemCopy);
    // no handle check: isLive walks the events' lent items, whose contents the main thread mutates while
    // this runs on any thread; release() alone already refuses anything the plugin does not own
    api.itemDestroy = [](FalconItem *handle) {
        if (handle != nullptr && !PluginApiGuard::release(handle))
            PluginApiGuard::refuse("itemDestroy", PluginApiGuard::Refusal::NotOwner);
    };
    api.itemIsEmpty = FALCON_API_GUARD_OR(itemIsEmpty, 1);
    api.itemIdentifier = FALCON_API_GUARD(itemIdentifier);
    api.itemCount = FALCON_API_GUARD(itemCount);
    api.itemMaxStackSize = FALCON_API_GUARD(itemMaxStackSize);
    api.itemMaxDurability = FALCON_API_GUARD(itemMaxDurability);
    api.itemSetCount = FALCON_API_GUARD(itemSetCount);
    api.itemDamage = FALCON_API_GUARD(itemDamage);
    api.itemSetDamage = FALCON_API_GUARD(itemSetDamage);
    api.itemCustomName = FALCON_API_GUARD(itemCustomName);
    api.itemSetCustomName = FALCON_API_GUARD(itemSetCustomName);
    api.itemLoreCount = FALCON_API_GUARD(itemLoreCount);
    api.itemLore = FALCON_API_GUARD(itemLore);
    api.itemSetLore = FALCON_API_GUARD(itemSetLore);
    api.itemEnchantmentLevel = FALCON_API_GUARD(itemEnchantmentLevel);
    api.itemSetEnchantmentLevel = FALCON_API_GUARD(itemSetEnchantmentLevel);
    api.playerInventorySize = FALCON_API_GUARD(playerInventorySize);
    api.playerInventoryItem = FALCON_API_GUARD(playerInventoryItem);
    api.playerSetInventoryItem = FALCON_API_GUARD(playerSetInventoryItem);
    api.playerGiveItem = FALCON_API_GUARD(playerGiveItem);
    api.playerSelectedSlot = FALCON_API_GUARD(playerSelectedSlot);
    api.playerSetSelectedSlot = FALCON_API_GUARD(playerSetSelectedSlot);
    api.playerArmorItem = FALCON_API_GUARD(playerArmorItem);
    api.playerSetArmorItem = FALCON_API_GUARD(playerSetArmorItem);
    api.playerOffhandItem = FALCON_API_GUARD(playerOffhandItem);
    api.playerSetOffhandItem = FALCON_API_GUARD(playerSetOffhandItem);
    api.playerClearInventory = FALCON_API_GUARD(playerClearInventory);
}
