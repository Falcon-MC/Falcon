#pragma once

// watching the end credits: neither ticked nor hurt
struct IsShowingCreditsFlagComponent {};

struct PlayerIsSleepingFlagComponent {};

// /controlscheme chose the player's scheme: it stays under the next camera that allows it
struct ControlSchemeSetByCommandComponent {};

// a teleport was sent and the client did not acknowledge it yet
struct ServerPlayerTeleportingFlagComponent {};
