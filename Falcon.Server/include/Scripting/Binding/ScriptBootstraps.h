#pragma once

// script-side parts of the API; each source evaluates to a function: natives go in, official classes come out,
// and nothing reaches the global object
namespace ScriptBootstraps {
    // (names) => { classes, make(name, message, fields) }
    const char *errors();

    // gives every exported member the shape the game shows
    const char *shape();

    // (native) => { BlockPermutation, BlockType, BlockTypes, BlockStates, ItemType, ItemTypes, installJobs }
    const char *data();

    // (native) => { BlockVolumeBase, BlockVolume, ListBlockVolume, BlockLocationIterator }
    const char *volumes();

    // (native: showForm, closeAllForms, errors) => the classic form classes, responses and uiManager
    const char *ui();

    // (native: send, isBiome, isPlayer, errors) => the four biome setting classes and their getters
    const char *graphics();
    // (native: definition, ItemTypes, isItemStack, from*) => the loot classes and their LootTableManager, manager
    const char *loot();
}
