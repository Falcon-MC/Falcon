#pragma once

// as the last movement tick started; sitting in a boat keeps an actor out of the water
struct WasInWaterFlagComponent {};

struct WasInLavaFlagComponent {};

// only kept on players: the others make no sound with their head
struct ActorHeadWasInWaterFlagComponent {};
