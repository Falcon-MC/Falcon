# The game's components and Falcon

The server simulation components of Bedrock Dedicated Server 26.70: what each holds, what holds it in Falcon today,
and which step of the migration moves it. Read [README.md](README.md) first: it says how a component is written and
how a field moves.

Sources:

- the type names the BDS 26.70 Linux binary registers with EnTT, 12,758 of them, filtered to the server simulation
  components ([The filter](#the-filter));
- the Windows client 26.70: where each component's type name is used, the components each system's view declares,
  and the order the server registers its systems in ([The game's system order](#the-games-system-order));
- the entity definition files (`minecraft:` JSON components) and Falcon's code as of this commit.

What a component holds is confirmed only where the **Holds** column says **[C]** or **[J]**. The client gives
component names, the views that use them and the order of the systems; it does not give field layouts here, so a
field list for an **[N]** component is a reading of its name and of what Falcon does today. Check the client before
copying fields from an **[N]** line.

## Counts

651 components: the 639 of the first filter and 12 it missed. 332 of them match state Falcon has today and are detailed
below; the others are one line each.

| Phase | same name | same name, outside EnTT | rename, split or replace | to create | not needed | out of scope | later | Total | Detailed |
|---|---|---|---|---|---|---|---|---|---|
| Socle | 10 | 0 | 33 | 51 | 0 | 0 | 0 | 94 | 78 |
| Movement and physics | 0 | 9 | 3 | 130 | 0 | 0 | 0 | 142 | 84 |
| Player | 0 | 0 | 0 | 45 | 0 | 0 | 0 | 45 | 33 |
| Combat, effects, AI, projectiles and vehicles | 1 | 0 | 25 | 213 | 0 | 0 | 0 | 239 | 128 |
| Not on the list | 0 | 0 | 0 | 0 | 72 | 44 | 15 | 131 | 9 |
| **Total** | 11 | 9 | 61 | 439 | 72 | 44 | 15 | **651** | **332** |

## What changes the plan

1. **Two of Falcon's "same name" components mean something else in the game.**
   - The game's `ActorOwnerComponent` is the entity's link to its actor object, the job of Falcon's `ActorComponent`
     (`Actor *mActor`). It is used in about 140 places in the client, most of them system views.
   - Falcon's `ActorOwnerComponent` holds the unique id of a projectile's shooter. The game has no component for it:
     a projectile's or a tamed mob's owner is part of the synched actor data.
   - The game's own `ActorComponent` is read in six places only, next to its level tick tracking.
   - So the socle renames `ActorComponent` to `ActorOwnerComponent`, and the owner id goes back into `ServerActor`
     until `SynchedActorDataComponent` exists. Eleven of Falcon's components keep their name, not thirteen.
2. **One registry for every dimension.** The game puts `DimensionTypeComponent` on its actors: about 60 of its
   views list it next to `StateVectorComponent`, some next to `ActorOwnerComponent` or `MobFlagComponent`. Tagging
   actors with their dimension only makes sense in one registry for all dimensions (inferred, not seen directly).
   Falcon has one registry per `Level`, and a Falcon `Level` is a dimension: every dimension change copies the
   components into another registry (`_transferLevelEntityState`), and code compares registries to tell whether two
   actors share a dimension (`ActorPushSystem`, `ServerNetworkHandler::_resolvePostMoveMob`). The socle moves the
   registry to `World` first; the rest is simpler after it.
3. **Falcon has a second ECS for the player movement.** `PlayerMovementRegistry` keeps ten structs in
   `std::unordered_map` pools, outside EnTT. Six carry game names (`StateVectorComponent`, `MoveInputComponent`,
   `MovementAbilitiesComponent`, `AutoClimbTravelFlagComponent`, `WaterTravelFlagComponent`,
   `LiquidTravelFlagComponent`), and their `StateVectorComponent` is not the actor's one. Four have no game name
   (`PlayerTravelComponent`, `PlayerPredictionComponent`, `PlayerLiquidContactComponent`, `PlayerPoseComponent`), nor
   has `MovementTraceComponent`, a member of `PlayerMovementValidator`. The movement work folds them into the actor
   registry under game names, or makes them plain structs of the simulation without the `Component` suffix.
4. **A fifth of the list is not for the actor work.** 44 item components (`...ItemComponent`), 53 client or
   presentation components, 15 level or dimension components and 19 others (Education, the game's own adapters) are
   listed for completeness only, under [Not on the list](#not-on-the-list).
5. **The game ticks by pass, Falcon by actor.** The game moves every actor (players and mobs) in one movement pass,
   then runs the goals and the controls, then one pass per component. Falcon ticks each player (`_tickPlayer`), then
   each actor in turn (`tickActors`) with the mob AI queued after its move. Matching the game's order changes
   behaviour (who moves first, when a timer fires): each such change is a gameplay change and is tested as one.
6. **Most of the player's state is not simulation.** `Actor` has 27 data members plus the 9 of its
   `StateBacking`, `ServerActor` 28, `MobActor` 95, `ServerPlayer` 158 (185 with the structs it holds by value). Of
   the player's 185, 48 are movement and 13 combat; the other 124 are session, inventory, interface and network
   state, most of which stays out of components.

## The socle

The base work, in dependency order. Each step builds and passes the tests on its own, and is measured with
`FalconActorTickBench`. "Direct uses" are the files that name the Falcon component today; "accessors" are the calls
that keep their signature and change body.

### Step 1: the registry

1. **Move the registry to `World`.** One `entt::registry` per world, shared by its levels, with
   `ActorRegistryLifetime` in its context as today.
   - Emplace `DimensionTypeComponent` (the `DimensionType`) on every actor entity. `Actor::moveToLevel` inside the
     same world only replaces it. `mWorldId` stays a member (multiple worlds are Falcon's own).
   - Code that compares registries to mean "same dimension" compares `DimensionTypeComponent` instead:
     `ActorPushSystem.cpp` (`sharesLevel`, `resolveContact`), `ServerNetworkHandler::_resolvePostMoveMob`,
     `_applyPostMovePlayerPushes`, `_queuePostMoveMobAi` and `MobAiLevel` in `ServerNetworkHandlerActors.cpp`.
   - Files: `Level.h`, `Level.cpp` (`mActorRegistry`, `getActorRegistry`, `_detachActors`, `operator=`), `World.h`,
     `World.cpp`, `Actor.cpp` (`moveToLevel`, `setDimension`, `_releaseLevelEntity`, `_resetLevelEntity`),
     `ServerNetworkHandler.h` (`ActorTickMembership`, `MobAiLevel`), `tests/ActorLevelRegistryTests.cpp`.
2. **Give every actor its entity from its creation** if the world is known then; otherwise keep the detached copies
   for the window between `ActorClassRegistry::create` and the first `moveToLevel` only (loading, spawning).
   `loadNbt` runs in that window.
3. **`ActorComponent` becomes `ActorOwnerComponent`** (the game's: the entity's actor), and Falcon's
   `ActorOwnerComponent` (`int64_t mUniqueId`) leaves the registry for a `ServerActor` member.
   - Direct uses: `Actor.cpp`, `Level.cpp`, `ServerNetworkHandlerActors.cpp` (the post-move AI view);
     `ServerActor.h`, `ServerActor.cpp` (`mDetachedActorOwner`, `mActorOwner`); `tests/ActorLevelRegistryTests.cpp`.
   - Accessors kept: `ServerActor::getOwnerUniqueId` and its setter (14 files; most in
     `ServerNetworkHandlerActors.cpp`, `VibrationListener.cpp`, `WitherActor.cpp`, `ScriptEntityComponents.cpp`).
4. **Identity**: `ActorUniqueIDComponent` (`Actor::mUniqueId`), `RuntimeIDComponent` (`mRuntimeId`),
   `ActorDefinitionIdentifierComponent` (`ServerActor::mIdentifier`, `MobActor::mSpawnEvent`). Values set once,
   written by `setUniqueId` for the unique id; the accessors stay. `ActorTypeComponent` (the game's numeric actor
   type) waits: Falcon has no numeric type, `ServerActor::getTypeId` returns the identifier.
5. **Kind flags.** Keep `PlayerComponent`, `MobFlagComponent`, `ItemActorFlagComponent`, `PaintingFlagComponent`,
   `ExperienceOrbFlagComponent`, `FireworksRocketFlagComponent`, `MinecartFlagComponent`, `BoatFlagComponent`.
   - `ProjectileActorFlagComponent`, `ThrownProjectileActorFlagComponent` and `ArrowFlagComponent` become
     `ProjectileFlagComponent`; a thrown trident also gets `ThrownTridentFlagComponent`. Where Falcon told thrown and
     shot projectiles apart with a flag, ask the class (a virtual method) or `ProjectileComponent`.
   - Drop the `ActorTypeFlag` bits once every actor has its entity from creation.
   - Direct uses: `ActorKindComponents.h`, `Actor.h`, `Actor.cpp`, `ServerNetworkHandlerActors.cpp`
     (`hasActorKind`), `ProjectileActor.h`, `ExperienceOrbActor.h`, `PaintingActor.cpp`, `ItemActor.cpp`,
     `BoatActor.cpp`, `MinecartActor.cpp`, `ServerPlayer.cpp`, `ActorPushSystem.cpp`, `RideControlSystem.cpp`,
     `EntityFilter.cpp`, `SwimWithEntityGoal.cpp`, `LiquidBlocksFetch.cpp`, `ServerNetworkHandlerPlayerTick.cpp`.

### Step 2: values instead of facades

One component at a time, in this order: each one is read by the ones after it.

| # | Game component(s) | Falcon members it replaces | Direct uses | Accessors kept (files calling them) |
|---|---|---|---|---|
| 1 | `StateVectorComponent` (position, previous position, position delta) | `ActorComponents::StateVectorComponent::State::mPosition`, `mMotion` | `Actor.h`, `Actor.cpp`, `ActorPushSystem.cpp`; friends `ActorMovementSystem` and `PostMoveTravelVelocitySystem` reach `_movementState()` | `getPosition`, `setPosition`, `getMotion`, `setMotion`, `teleport`: writers in 80 files, most in `ServerNetworkHandlerActors.cpp`, `RideControlSystem.cpp`, `ItemActorHandler.cpp`, `ServerNetworkHandlerStorage.cpp`, `RideSystem.cpp`, `Explosion.cpp`, `MoveControl.cpp`; readers almost everywhere |
| 2 | `ActorRotationComponent`, `ActorHeadRotationComponent`, `MobBodyRotationComponent` | `ActorMetadataComponent::State::mRotation` (x pitch, y yaw, z head yaw) | `Actor.h`, `Actor.cpp` | `getRotation`, `setRotation`: 86 files, writers in 34 (`RideControlSystem.cpp`, `ItemFrameBlock.cpp`, `SimulatedPlayerController.cpp`, `ServerNetworkHandlerActors.cpp`, `PluginApiEntities.cpp`) |
| 3 | `ActorDataFlagComponent` | `ActorMetadataComponent::State::mFlags` (`ActorFlags`); `ActorMetadataComponent` is then gone | `Actor.h`, `Actor.cpp` | `getFlags`: 96 files, writers in 43 (`MobEffect.cpp`, `ServerNetworkHandlerItemUse.cpp`, `SnackGoal.cpp`, `RideSystem.cpp`) |
| 4 | `AABBShapeComponent` | `AABBDimensionsComponent::mSize`; the box `ServerActor::getBoundingBox` builds; `ServerActor::mCollisionScale`, `MobActor::mScale`, `ServerPlayer::mScale` feed it | `Actor.h`, `Actor.cpp` | `getSize`, `getBoundingBox`, `getCollisionScale`: 79 files (`WardenGoals.cpp`, `ActorPushSystem.cpp`, `ServerPlayer.cpp`, `MobAnger.cpp`, `GameTestRunner.cpp`) |
| 5 | `OnGroundFlagComponent`, `HorizontalCollisionFlagComponent`, `FallDistanceComponent`, `BlockMovementSlowdownMultiplierComponent` | `ActorCollisionStateComponent`: `mOnGround`, `mHorizontalCollision`, `mFallDistance` (`mHighestPosition` is how Falcon computes it), `mStuckMultiplier` and `mStuck` (present or not) | `Actor.h`, `Actor.cpp` | `isOnGround`, `setOnGround`, `hasHorizontalCollision`, `setHorizontalCollision`, `makeStuckInBlock`, `takeStuckMultiplier`, the fall distance methods: 52 files (`PostMoveTravelVelocitySystem.cpp`, `MovementHandler.cpp`, `ActorMovementSystem.cpp`, `RideControlSystem.cpp`, `ItemActorHandler.cpp`) |
| 6 | `AttributesComponent` | `ActorAttributesComponent::mAttributes` (`ActorAttributes`) | `Actor.cpp` | `getAttributes` and the health, food and experience methods built on it: 27 files for the first five (`MobEffect.cpp`, `ServerNetworkHandlerActors.cpp`, `PluginApiEffects.cpp`, `ServerNetworkHandlerStorage.cpp`, `ServerNetworkHandlerHealth.cpp`) |
| 7 | `MobEffectsComponent` | `ActorEffectsComponent::mEffects` (`MobEffectManager`) | `Actor.cpp` | `getEffects`, `addEffect`, `removeEffect`, `hasEffect`, `getEffect`, `tickEffects`, `refreshVisibleEffects`: 48 files (`PluginApiEffects.cpp`, `ScriptEntityBinding.cpp`, `ServerNetworkHandlerActors.cpp`, `TrialSpawnerBlockActor.cpp`, `TotemItem.cpp`) |
| 8 | `ActorEquipmentComponent` | `MobEquipmentComponent::mEquipment` (`MobEquipment`, `mLoadedStrength` goes to `StrengthComponent` later); players: `PlayerInventory::mArmor`, `mOffhand` | `MobActor.h`, `MobActor.cpp` | `MobActor::getEquipment`: 30 files (`MobShareables.cpp`, `ReplaceItemCommand.cpp`, `ShareItemsGoal.cpp`, `CrossbowItem.cpp`, `DrinkPotionGoal.cpp`); player armor and offhand accessors: 35 files (`ServerPlayer.cpp`, `ServerNetworkHandlerHealth.cpp`, `ServerNetworkHandlerInventory.cpp`, `InventoryHandler.cpp`, `EntityFilter.cpp`). The players' containers move in the player phase |
| 9 | `BreathableComponent` | `MobBreathingComponent::mAirSupply`, the definition's `Breathable` fields; players: `ServerPlayer::mAirSupply` | `MobActor.h`, `MobActor.cpp` | `getAirSupply`, `setAirSupply`, `getMaxAirSupply`: `MovementHandler.cpp`, `ScriptEntityComponents.cpp`, `SwimUpForBreathGoal.cpp`, `ServerNetworkHandler.cpp` |
| 10 | `OnFireComponent`, `IsDeadFlagComponent`, `WasHandledBySculkCatalystFlagComponent`, `MobHurtTimeComponent` | `ActorCombatComponent::State`: `mFireTicks`, `mIsDead`, `mHandledBySculkCatalyst`, `mAttackTime` (assumed to be the hurt time). `mFreezingBlockTick` waits for `InsideBlockWithPosAndBlockComponent<PowderSnowBlockFlag>` (movement). `mNoDamageTicks`, `mSpawnInvulnerabilityTicks`, `mLastDamageAmount` and the knockback override have no component found: back into `Actor` | `Actor.h`, `Actor.cpp` | fire methods: 22 files (`FireSystem.cpp`, `ServerNetworkHandlerPlayerTick.cpp`, `WaterMoveSystem.cpp`, `ServerNetworkHandlerWeather.cpp`, `CauldronBlock.cpp`); `isDead`, `setDead`: 63 files (`ServerNetworkHandlerHealth.cpp`, `ServerPlayer.cpp`, `ServerNetworkHandlerActors.cpp`); hurt timers: 7 files (`ServerNetworkHandlerHealth.cpp`, `ServerPlayer.cpp`) |
| 11 | `ActorLimitedLifetimeComponent`, `DeathTickingComponent` | `ActorLifetimeComponent::State::mLimitedLifeTicks`, `mDeathTicks`; `mLifetimeTicks` (the actor's age) has no component found: back into `Actor` | `Actor.h`, `Actor.cpp` | lifetime methods: `ServerNetworkHandlerActors.cpp`, `EndDragonFight.cpp`, `Molang.cpp`, `SummonEntityGoal.cpp` |
| 12 | `TagsComponent<IDType<LevelTagSetIDType>>` | `ActorTagsComponent::mTags` (the game keeps an id into a tag set the level shares; Falcon may keep its strings inside the component until a shared set exists) | `Actor.cpp` | `getTags`, `hasTag`, `addTag`, `removeTag`: `ScriptEntityBinding.cpp`, `PluginApiActors.cpp`, `TagCommand.cpp`, `ScriptPoiBinding.cpp`, `PluginApiEntities.cpp` |
| 13 | `PassengerComponent`, `VehicleComponent` | `ActorRideComponent::State::mVehicleId`, `mPassengers` | `Actor.h`, `Actor.cpp` | ride methods: 45 files (`RideSystem.cpp`, `ServerNetworkHandlerPlayerTick.cpp`, `BoatActor.cpp`, `ActorPushSystem.cpp`, `EntityFilter.cpp`) |
| 14 | `PortalCooldownDurationComponent` [N], `DimensionTransitionComponent` [N] | `ActorPortalComponent::State::mCooldown`; `mSearch`, `mLastContactTick`, `mContactTicks` back into `Actor` until the dimension work, as the two names say too little | `Actor.h`, `Actor.cpp` | portal methods: `PortalBlock.cpp`, `EndPortalBlock.cpp`, `BlockContactSystem.cpp`, `InventoryManager.cpp` |
| 15 | `ProjectileComponent`, `ProjectileFlagComponent` | `ProjectileStateComponent::mState` (`ProjectileState`: `ProjectileData`, Falcon's settings struct `ProjectileComponent`, which the game component replaces, and `HomingProjectileState`, which stays in the shulker bullet's class); `ServerActor::mIsProjectile` | `ServerActor.h`, `ServerActor.cpp` | `getProjectileData`, `getProjectileComponent`, `isProjectile`: 31 files, 34 calls in `ServerNetworkHandlerActors.cpp`, then `FireworkRocketItem.cpp`, `MobShooter.cpp`, `VibrationListener.cpp`, `TridentItem.cpp` |
| 16 | `TimerComponent`, `SchedulerComponent`, `AttackCooldownComponent`, `DamageOverTimeComponent` (same name) | `MobTimerComponent`, `MobSchedulerComponent`, `MobAttackCooldownComponent` and their `mDetached*` copies | `MobTimedEventsComponent.h`, `MobActor.h`, `MobActor.cpp` | none outside `MobActor`: `tests/TimedEntityEventsTests.cpp`, `tests/DamageOverTimeTests.cpp` cover them |
| 17 | `TeleportComponent`; `TeleportToRequestComponent`, `ActorSetPositionRequestComponent` when the teleport pass moves | `MobTeleportStateComponent::mCountdown` and `MobActor::mDetachedTeleport` | `MobTeleport.h`, `MobTeleport.cpp`, `MobActor.h`, `MobActor.cpp` | `teleport`: 21 files (`EndGatewayBlockActor.cpp`, `RideSystem.cpp`, `SleepGoal.cpp`, `TeleportCommand.cpp`, `SpreadPlayersCommand.cpp`); `tests/EndermanTeleportTests.cpp` |
| 18 | `NavigationComponent`, `MoveControlComponent`, `LookControlComponent`, `JumpControlComponent`, `BodyControlComponent`; `GoalSelectorComponent` stays | `MobMovementControlComponent::mControls` (`MobMovementControls`: `mNavigation`, `mMove`, `mLook`, `mJump`; `mRideControl` has no game component and stays with the ride code) | `MobActor.h`, `MobActor.cpp`, `ServerNetworkHandlerActors.cpp` (the post-move AI view) | the control getters of `MobActor`, used by the goals under `World/Actor/AI` |

### Step 3: the other renames

Data and code stay as they are; only the name and the split change. Their logic moves in the domain phases.

| Falcon component | Game component(s) | Note |
|---|---|---|
| `MobBreedingStateComponent` | `BreedableComponent` (`mLoveTicks`, `mBreedCooldown`), `AgeableComponent` (`mAgeTicks`) | |
| `MobTamingStateComponent` | `TameableComponent`, `SitComponent` (`mSitting`), `MountTamingComponent` (`mTemper`) | the owner id (`mOwnerId`, `mSyncedOwnerId`, `mOwnerless`, `mLegacyOwnerName`) goes to `MobActor` until `SynchedActorDataComponent` |
| `MobSensorStateComponent` | `EntitySensorComponent`, `LookedAtComponent` (`mLookedAt`) | |
| `MobEffectAuraStateComponent` | `MobEffectComponent` | `minecraft:mob_effect` |
| `MobEntitySpawnerComponent` | `SpawnActorComponent` | `minecraft:spawn_entity` |
| `MobEquipmentChangedComponent` | `OnEquipmentChangedComponent` | |
| `PlayerPushRequestComponent` | `PushActorsRequestComponent` | |
| `FishingHookStateComponent` | `FishingHookFlagComponent` | the hook's state goes back into `FishingHookActor` |
| `MobDefinitionComponent` | none; `AmbientSoundServerComponent` for `MobDefinitionState::mAmbientSounds` | the definition state goes back into `MobActor` |
| `PlayerInventoryComponent` | none | the inventory goes back into `ServerPlayer` |
| `PostMoveMobAiRequestComponent` | none | goes when the goals and controls run as passes in the game's order |

All 34 Falcon components without a game name are in steps 2 and 3: `AABBDimensionsComponent`,
`ActorAttributesComponent`, `ActorCollisionStateComponent`, `ActorCombatComponent`,
`ActorComponents::StateVectorComponent`, `ActorEffectsComponent`, `ActorLifetimeComponent`, `ActorMetadataComponent`,
`ActorPortalComponent`, `ActorRideComponent`, `ActorTagsComponent`, `ArrowFlagComponent`,
`BoatMovementInputComponent`, `FishingHookStateComponent`, `MobAttackCooldownComponent`, `MobBreathingComponent`,
`MobBreedingStateComponent`, `MobDefinitionComponent`, `MobEffectAuraStateComponent`, `MobEntitySpawnerComponent`,
`MobEquipmentChangedComponent`, `MobEquipmentComponent`, `MobMovementControlComponent`, `MobSchedulerComponent`,
`MobSensorStateComponent`, `MobTamingStateComponent`, `MobTeleportStateComponent`, `MobTimerComponent`,
`PlayerInventoryComponent`, `PlayerPushRequestComponent`, `PostMoveMobAiRequestComponent`,
`ProjectileActorFlagComponent`, `ProjectileStateComponent`, `ThrownProjectileActorFlagComponent`. With
`ActorComponent` and `ActorOwnerComponent` (step 1) that is 36 changes; 11 components stay as they are.

## The game's system order

The server registers its systems in one list, with the movement tick nested in it; the order below is that list.
It is assumed to be the order they tick in. Each entry is what the pass does, with the components it is about.

1. **Before the movement**: level chunk ticking; armor moved to the body slot (`NeedsUpgradeToBodySlotFlagComponent`);
   the player movement rate and the throttled player tick; abilities (`AbilitiesComponent`).
2. **The movement tick**, for actors with `ActorMovementTickNeededComponent`:
   1. actors outside valid chunks are left out; ticks spent in unloaded chunks (`UnloadedChunkTimerComponent`);
      player teleport protection; components refreshed; the per-tick components reset; swim amount
      (`SwimAmountComponent`);
   2. passengers: those without a seat are removed, rider exit events, removals (`RemovePassengersComponent`,
      `PendingRemovePassengersComponent`), link packets;
   3. teleports asked with `TeleportToRequestComponent`;
   4. the normal tick, unless skipped (`SkipNormalTickComponent`, `PermanentSkipNormalTickComponent`):
      - vehicle input switch, teleport interpolation reset, cushioned landings (`CushionSurvivalComponent`),
        players flagged for collision, previous walk distance (`WalkDistComponent`);
      - water state (`UpdateWaterStateRequestComponent`): liquids, in lava, in water, under water
        (`WasInLavaFlagComponent`, `WasInWaterFlagComponent`, `ActorHeadInWaterFlagComponent`), splashes, lava resets
        the fall distance, standing in a cauldron;
      - previous rotation (`ActorRotationComponent`), minecart snap to the rail and position before the rail move;
      - **the move with collision**: the block slowdown (`BlockMovementSlowdownMultiplierComponent`), collision
        shapes for rewinds, the collision move (`AABBShapeComponent`, `StateVectorComponent`), sneaking at edges
        (`SneakingComponent`), pushing out of blocks (`DepenetrationComponent`), step up (`MaxAutoStepComponent`),
        finishing the move, walk distance, fall damage check and validation (`FallDistanceComponent`,
        `FallDamageResultComponent`), the player's post move;
      - minecart after the rail, interpolation, soul speed, ladders reset the fall distance;
      - **the AI step**:
        - the witch's pre-AI state;
        - **player input**: the queued inputs (`ServerPlayerMovementComponent`, `ServerPlayerCurrentMovementComponent`),
          client prediction checks, player actions (`PlayerActionComponent`), abilities for the input, the player's
          box state, the move input (`MoveInputComponent`), riding jump power reset (`JumpRidingScaleComponent`), the
          move vector, sprint, swim, fly, glide, scaffolding and sneak triggers (`SneakingComponent`), item use
          slowdown, attributes, the fly permission (`PermissionFlyFlagComponent`), friction resets
          (`FrictionModifierOverrideComponent`), vertical fly speed, rotation and velocity, jump input, horizontal pose
          (`IsHorizontalPoseFlagComponent`), offsets (`VanillaOffsetComponent`), the previous input, the players' fall
          distance reset;
        - immobile mobs (`MobIsImmobileFlagComponent`), the AI update, after the AI, end of jump, travel filter
          (`SkipMobTravelComponent`) and intent, no-jump delay (`JumpTicksComponent`), mob jump (`MobJumpComponent`,
          `JumpFromGroundRequestComponent`), the player's position before the travel (`PlayerPreMobTravelComponent`),
          suffocation and its damage (`MobIsSuffocatingFlagComponent`);
        - **the legacy actor tick**: what is still in the actor object;
        - breath sounds; travel filters; vehicle air control and vertical move; boat move control
          (`BoatMovementComponent`, `BoatPaddleComponent`); the travel type (`GroundTravelFlagComponent`,
          `WaterTravelFlagComponent`, `LavaTravelFlagComponent`, `AirTravelFlagComponent`,
          `GlidingTravelFlagComponent`, `LevitateTravelFlagComponent`, `AutoClimbTravelFlagComponent`); the travel
          move (`MoveRequestComponent`); **the move with collision** again; no fall damage after an impulse
          (`PostImpulseFallDamagePreventionComponent`); gliding collision damage; movement stats; **pushing**
          (`PushActorsRequestComponent`); player speed reset; the post-AI-step tick;
      - frost walker, the post normal tick, bounces (`BounceComponent`), position mode reset, pushing;
   5. passengers placed (`PassengersToPositionComponent`, `PositionPassengerRequestComponent`), seats, rotation lock
      of block passengers;
   6. food exhaustion (`ExhaustionComponent`), blocks the actor is inside (`InsideBlockComponent` and the
      `InsideBlockWith...` components), slowdown cleanup, sleep counter (`SleepCounterComponent`), the final player
      movement, vehicles reset the fall distance.
3. **After the movement**: server camera; server animation; chunks saved around players; loot; line of sight
   (`VisibilityCacheComponent`); **goals** (`GoalSelectorComponent`); flocking; **freezing** (`FreezingComponent`);
   **navigation, move, jump and look controls** (`NavigationComponent`, `MoveControlComponent`,
   `JumpControlComponent`, `LookControlComponent`); trade; dwellers; environment sensor; raid queue; burning in
   daylight (`BurnsInDaylightComponent`); **body control** (`BodyControlComponent`); raid boss; **age**
   (`AgeableComponent`); **attack cooldown** (`AttackCooldownComponent`); dash; **breeding** (`BreedableComponent`);
   bribes; **explosions** (`ExplodeComponent`); **anger** (`AngryComponent`); **breathing** (`BreathableComponent`);
   **damage over time** (`DamageOverTimeComponent`); **projectiles** (`ProjectileComponent`); **teleport**
   (`TeleportComponent`); mount taming; drying out; peek; boost; transformation; trail; target nearby; look-at;
   hopper minecarts; rail activators; the Education agent; **entity spawning** (`SpawnActorComponent`); dance;
   balloons; insomnia; **scheduler** (`SchedulerComponent`); time markers; behaviours; block breaking; door
   annotations; out of the world; **despawn** (`DespawnComponent`); hurt on condition; interact; **area attack**
   (`AreaAttackComponent`); **effect aura** (`MobEffectComponent`); effects on death; **entity sensor**
   (`EntitySensorComponent`); group size; celebrate hunt; inside-block notifier; home; **limited lifetime**
   (`ActorLimitedLifetimeComponent`); combat regeneration; **fire** (`OnFireComponent`); NPC; player movement
   correction; vibration listener; anger level; heartbeat; movement game events; recipe unlocking; motion sync to
   clients; moving flag; position delta after the tick (`PostTickPositionDeltaComponent`); previous position; out of
   the world; block break sensor; crop growing; chunk moves (`ActorChunkMoveFlagComponent`); sound events; experience
   orbs (`SpawnExperienceOrbRequestQueueComponent`); event requests; player actions cleared; dispatcher; input
   permission events; aim assist; vehicle input cleared (`VehicleInputIntentComponent`).

Not in that list, so not placed: the effects tick (its requests are `TickMobEffectsSystem::...` components), timers
(`TimerComponent`) and attributes; they are assumed to run in the legacy actor tick until found.

Falcon today, for comparison: every player first (`_tickPlayer`: input and movement, combat timers, fire, effects),
then each actor in turn (`tickActors`: lifetime, death, suffocation, block contact, freezing, effects, then the
projectile move or the actor's own `tick`: fire, sunlight, movement), the mob goals and controls queued after each
mob's move (`_applyPostMoveMobAi`).

### Per-tick components

The game removes these from every entity at a fixed point of each tick; a pass adds them and the passes after it read
them. Falcon does the same with a `remove` or `clear` in the pass that owns them.

`ActorChunkMoveFlagComponent`, `ActorDiedComponent`, `ActorMovementTickNeededComponent`,
`InterpolateMovementNeededComponent`, `ActorTickedComponent`, `AutoStepRequestFlagComponent`,
`BlockMovementSlowdownAppliedComponent`, `BuoyancyFloatRequestComponent`, `EmitParticleRequestComponent`,
`ExecuteEventOnBlockRequestComponent`, `FallDamageResultComponent`, `FrictionModifierOverrideComponent`,
`HorseWasOnGroundPreTravelComponent`, `MinecartPreNormalTickBlockPosComponent`,
`SlimeWasOnGroundPreNormalTickComponent`, `WitherBossPreAIStepResultComponent`, `IgnoresEntityInsideFlagComponent`,
`InsideBubbleColumnBlockComponent`, the seven `InsideBlockWithPos...` components, `InsideOnewayBlockComponent`,
`InsideSlowingSweetBerryBushBlockComponent`, `ItemUseSlowdownModifierComponent`, `JumpFromGroundRequestComponent`,
`LocalPlayerJumpRequestComponent`, `LavaSlimeJumpRequestComponent`, `SquidJumpRequestComponent`,
`OtherJumpRequestComponent`, `MobIsImmobileFlagComponent`, `MoveRequestComponent`,
`MoveTowardsClosestSpaceFlagComponent`, `MovedOnSpawnComponent`, `PlayerInputRequestComponent`,
`PositionPassengerRequestComponent`, `PostGameEventRequestComponent`, `ResetTargetRequestComponent`,
`RewindCollisionShapesComponent`, `ServerPlayerCurrentMovementComponent`, `SkipAiStepComponent`,
`SkipNormalTickComponent`, `SkipMobTravelComponent`, `SetHomePositionRequestComponent`,
`ShouldPlayMovementSoundComponent`, `ShouldPlayStepSoundComponent`, `SnapOnRailComponent`,
`StandOnSpeedAlteringBlockFlagComponent`, `StandOnOtherBlockFlagComponent`, `TriggerJumpRequestComponent`,
`PowerJumpFlagComponent`, `DashJumpFlagComponent`, `UpdateWaterStateRequestComponent`,
`PostSplashGameEventRequestComponent`, `WaterSplashEffectRequestComponent`, `VehicleInputIntentComponent`.

## Falcon state with no game component

It stays in the classes, or leaves the registry.

- Falcon's `ActorOwnerComponent` (a projectile's shooter) and `MobTamingStateComponent`'s owner fields: synched actor
  data in the game.
- `PlayerInventoryComponent`: the inventory stays a `ServerPlayer` member.
- `FishingHookStateComponent`: back into `FishingHookActor`; the game has only `FishingHookFlagComponent`.
- `MobDefinitionComponent`: the definition state (component groups, active components) stays in `MobActor`; a player's is
  `PlayerDefinition`.
- `PostMoveMobAiRequestComponent`: Falcon's scheduling, gone once the passes follow the game's order.
- `ArrowFlagComponent`, `ThrownProjectileActorFlagComponent`: `ProjectileFlagComponent` and the classes.
- In `ActorCombatComponent`: `mNoDamageTicks`, `mSpawnInvulnerabilityTicks`, `mLastDamageAmount`, the four knockback
  override fields (a plugin feature).
- In `ActorLifetimeComponent`: `mLifetimeTicks`. In `ActorPortalComponent`: `mSearch`, `mLastContactTick`,
  `mContactTicks` until the dimension work names them. In `ActorCollisionStateComponent`: `mHighestPosition`.
- `MobMovementControls::mRideControl` (`RideControlState`): the ride code.
- The movement pipeline's `PlayerTravelComponent`, `PlayerPredictionComponent`, `PlayerLiquidContactComponent`,
  `PlayerPoseComponent`, `MovementTraceComponent`: split into game components where the game has them
  (`SneakingComponent`, `IsHorizontalPoseFlagComponent`, `StandOnSpeedAlteringBlockFlagComponent`,
  `FrictionModifierOverrideComponent`), the rest stays local to the simulation under a name without `Component`.
- Network and session bookkeeping: `ServerActor::mSyncedPosition`, `mSyncedRotation`, `mMovesSent`; the player's
  login, chunk, pack, acknowledgement and packet cache members; plugin-drawn actors (`isDrawnByPlugin`).

## The filter

The first filter took 639 of the 12,758 names. Checked against the full list:

- **Added (12)**: the templated components the filter dropped (`TagsComponent<IDType<LevelTagSetIDType>>`, six
  `InsideBlockWithPosAndBlockComponent<...>` and `InsideBlockWithPosComponent<WaterlilyBlockFlag>`), and four server
  components dropped by their name: `ClientAcceptanceThresholdsComponent` (server movement acceptance, Falcon has
  it), `ClientInputLockComponent` (`/inputpermission`), `AmbientSoundServerComponent` (mob ambient sounds, Falcon has
  them), `VillagerV2FlagComponent`.
- **Kept on the list but not actor state**: the item components, the client and presentation components, and the
  level and dimension components; each has a line under [Not on the list](#not-on-the-list).
- **Left out, as the first filter did**: the server camera (`ServerCamera...`), loading screens, sounds other than the
  ambient sound timer, particles, the script input queue, the tripod camera, Editor, script and `SharedTypes` types.

## The map

Evidence in the **Holds** column: **[C]** seen in the client (the component's uses, a system's view of it, or its
removal at the end of the tick); **[J]** the component of the `minecraft:` entity JSON component of that name, whose
fields the definition files show and Falcon reads today; **[N]** from the name only, to check in the client before
relying on its fields.

**Status**: *same name* (Falcon has it under that name), *rename from*, *split from* (part of a Falcon component),
*replace* (state in a class or a non-game component goes there), *to create*, *not needed* (with the reason), *out of
scope* (item components), *later, level entity* (level or dimension state, after the actors).

### Socle

Matches Falcon state:

| Component | Domain | Holds | In Falcon today | Status |
|---|---|---|---|---|
| `BodyControlComponent` | ai | the control that turns the body after the yaw or the head: ticks the body has been still, the head yaw it counts from [C] | `BodyControlComponent::mBodyControl` (`BodyControl`) | same name |
| `GoalSelectorComponent` | ai | the target goals and the other goals [C] | `GoalSelectorComponent::mSelector` | same name |
| `JumpControlComponent` | ai | the jump asked by a goal, the power of minecraft:jump.static, the hops of minecraft:jump.dynamic by kind [C] | `JumpControlComponent::mJumpControl` (`JumpControl`); the powers stay with the definition | same name |
| `LookControlComponent` | ai | the control, the wanted position, pitch and yaw, the turn rates, whether each is wanted [C] | `LookControlComponent::mLookControl` (`LookControl`) | same name |
| `MoveControlComponent` | ai | the control, the wanted position, whether there is one, whether a breach is, max turn, speed multiplier [C] | `MoveControlComponent::mMoveControl` (`MoveControl`) | same name |
| `NavigationComponent` | ai | the navigation, the path, the capabilities of minecraft:navigation.*, the speed, the radius of the end, the last check for a stuck mob, the offset of the end that nothing sets [C] | `NavigationComponent::mNavigation` (`PathNavigation`) | same name |
| `AttributeRequestComponent` | attributes | request: add or remove modifiers, from the movement passes to the attributes: the sprint boost and the exhaustion of a player [C] | `ActorAttributes` is written at once | not needed: plumbing between two passes |
| `AttributesComponent` | attributes | the attributes and the list of those that changed, sent at the end of the tick. A value is its base plus the additions, plus the multiples of that sum, times the total multipliers, then kept in its bounds [C] | `AttributesComponent::mAttributes` (`ActorAttributes`), `Actor::getAttributes`; the effects work out the few values that have modifiers | same name |
| `BreathableComponent` | breathing | `minecraft:breathable` settings and the air supply [J] | `MobBreathingComponent::mAirSupply`, the definition's Breathable fields; players: `ServerPlayer::mAirSupply` | rename from `MobBreathingComponent` |
| `AABBRelativeSizeUpdateComponent` | collision | the head, the eyes, the breathing point and the mouth as shares of the box, ahead by its width and up by its height; the size pass turns them into offsets [C] | `MobActor::getPointShares`, given by the class of the mob: the head and the breathing point | same name |
| `AABBShapeComponent` | collision | the collision box and its width and height: the size of the definition times the scale, never under 0.005 [C: read with `StateVectorComponent` by the move] | `AABBShapeComponent::mSize`; the box is built from it and the position where one is needed | same name |
| `AbsoluteSizeUpdateComponent` | collision | the same four points when they do not follow the box [C] | the eyes of a player: `ServerPlayer` | not needed: no mob here has fixed points |
| `BlockMovementSlowdownMultiplierComponent` | collision | the speed multiplier a cobweb, berry bush or powder snow sets for the next move, one number per axis [C] | `BlockMovementSlowdownMultiplierComponent` | same name |
| `CollisionBoxComponent` | collision | `minecraft:collision_box`: width and height from the definition [J] | `EntityDefinitions::CollisionBox` of the active groups, read by `MobActor::definitionSize` | not needed: the compiled definition holds it |
| `FallDistanceComponent` | collision | the fall distance; a teleport clears it [C] | `FallDistanceComponent`; the highest point it is measured from (`Actor::mHighestPosition`) is Falcon's | same name |
| `HorizontalCollisionFlagComponent` | collision | flag: hit something sideways [C] | `HorizontalCollisionFlagComponent` | same name |
| `OnGroundFlagComponent` | collision | flag: on the ground; a move sent carries it, a teleport leaves it as it was [C] | `OnGroundFlagComponent` | same name |
| `IsDeadFlagComponent` | combat | flag: dead [N] | `ActorCombatComponent::State::mIsDead` | split from `ActorCombatComponent` |
| `OnFireComponent` | combat | the fire countdown [C: its own pass, cleared by powder snow] | `ActorCombatComponent::State::mFireTicks` and the `OnFire` flag | split from `ActorCombatComponent` |
| `WasHandledBySculkCatalystFlagComponent` | combat | flag: a sculk catalyst took this death [N] | `ActorCombatComponent::State::mHandledBySculkCatalyst` | split from `ActorCombatComponent` |
| `MobEffectsComponent` | effects | the active effects [N] | `ActorEffectsComponent::mEffects` (`MobEffectManager`), `Actor::getEffects` | rename from `ActorEffectsComponent` |
| `ActorEquipmentComponent` | equipment | the hand and armor containers [N] | `MobEquipmentComponent::mEquipment` (`MobEquipment`); players: `PlayerInventory::mArmor` and `mOffhand` | rename from `MobEquipmentComponent` |
| `ActorAddedFlagComponent` | identity | flag: the actor is in the level; the script and the actor passes view it [C] | `ServerNetworkHandler::mActors` holds the actors that are in a level | not needed: the map says it |
| `ActorDefinitionIdentifierComponent` | identity | the identifier in its parts (namespace, name, initial event) and whole [C] | `ActorDefinitionIdentifierComponent`: the whole identifier and the initial event | same name |
| `ActorIsBeingDestroyedFlagComponent` | identity | flag beside the request to leave a vehicle: the actor is going away [C: read by the ride passes] | `ServerNetworkHandler::removeActor` ejects everybody, then removes the actor | not needed: nothing runs in between |
| `ActorIsFirstTickFlagComponent` | identity | flag: until the end of the first tick: no splash, no ambient sound and no step yet [C: in the views of those passes] | `ServerActor::getLifetimeTicks` | not needed: the age says it |
| `ActorOwnerComponent` | identity | the entity's Actor object, owned by the entity [C: used in about 140 places, most of them system views] | `ActorOwnerComponent::mActor` | same name |
| `ActorRemovedFlagComponent` | identity | flag: removed, waiting for the end of the tick; most views leave it out [C] | the expired list of `tickActors`; an actor removed there is destroyed at once | not needed: no pass sees a removed actor |
| `ActorTickNeededComponent` | identity | flag: the actor is in the ticking area of a player [C] | an actor whose chunk is not loaded is saved with it and removed: every actor of `mActors` ticks | not needed: no actor waits |
| `ActorTickedComponent` | identity | per tick: the actor ticked; removed at the end of the tick [C] | every actor ticks | not needed: no pass has to ask |
| `ActorUniqueIDComponent` | identity | the unique id [C] | `ActorUniqueIDComponent` | same name |
| `DynamicPropertiesComponent` | identity | the dynamic properties scripts store on the actor, saved with it [C] | `DynamicPropertiesComponent` | same name |
| `EntityNeedsInitializeFlagComponent` | identity | flag: the first tick still has to run the first event of the actor [N] | `MobActor::mDefinitionStarted`, `mBorn` | not needed: only mobs have a first event |
| `EntityStorageKeyComponent` | identity | the key the actor is saved under [C: read when actors are added and saved] | the actors of a chunk are saved together, under the chunk | not needed: the storage has no key per actor |
| `PropertyComponent` | identity | the values of the entity properties and which of them changed since the last send; only the client_sync ones are sent [C] | `PropertyComponent` | same name |
| `RuntimeIDComponent` | identity | the runtime id [C] | `RuntimeIDComponent` | same name |
| `TagsComponent<IDType<LevelTagSetIDType>>` | identity | the actor's tags, as an id in a tag set the level shares [N] | `TagsComponent<IDType<LevelTagSetIDType>>`, as strings | same name |
| `BoatFlagComponent` | kind | flag: boat, given by its class [C] | `BoatFlagComponent` | same name |
| `ExperienceOrbFlagComponent` | kind | flag: experience orb [N] | `ExperienceOrbFlagComponent` | same name |
| `FireworksRocketFlagComponent` | kind | flag: firework rocket [N] | `FireworksRocketFlagComponent` | same name |
| `FishingHookFlagComponent` | kind | flag: fishing hook [N] | the class `FishingHookActor`, which holds its state | not needed: the class says it |
| `ItemActorFlagComponent` | kind | flag: item actor [N] | `ItemActorFlagComponent` | same name |
| `MinecartFlagComponent` | kind | flag: minecart [N] | `MinecartFlagComponent` | same name |
| `MobFlagComponent` | kind | flag: mob [N] | `MobFlagComponent` | same name |
| `PaintingFlagComponent` | kind | flag: painting [N] | `PaintingFlagComponent` | same name |
| `PlayerComponent` | kind | flag: player [N] | `PlayerComponent` | same name |
| `ProjectileFlagComponent` | kind | flag: projectile, given with `ProjectileComponent` [C] | `ProjectileFlagComponent` | same name |
| `ActorLimitedLifetimeComponent` | lifetime | flag of the actors with a limited life; the ticks left are actor data 78, which the client counts down too; its own pass removes the actor at zero [C] | `ActorLimitedLifetimeComponent`, with the ticks left | same name |
| `DeathTickingComponent` | lifetime | ticks since death [N] | `DeathTickingComponent` | same name |
| `ActorDataBoundingBoxComponent` | network | the scale (item 38) and the unscaled width and height (items 53 and 54) told to the clients [C] | `ActorDataBoundingBoxComponent` on mobs | same name |
| `ActorDataDirtyFlagsComponent` | network | one bit per actor data item changed since the last send; the send at the end of the tick takes them all [C] | `ActorDataDirtyFlagsComponent` on server actors, sent by the end of `tickActors`; the flag words mark themselves there. A few items are still sent where they change | same name |
| `ActorDataFlagComponent` | network | the three words of actor data flags, items 0, 92 and 139 [C] | `ActorDataFlagComponent::mFlags` (`ActorFlags`), `Actor::getFlags` | same name |
| `AutonomousActorComponent` | network | flag: added to the level as one that keeps ticking and stays known to the clients out of the actor range: the ender dragon [C] | `Actor::isAutonomous` | not needed: the class says it |
| `ConditionalBandwidthOptimizationComponent` | network | `minecraft:conditional_bandwidth_optimization`: the default values and the filtered ones: distance, dropped ticks, motion prediction hints (which the game only counts) [C] | `EntityDefinitions::BandwidthSettings`, read by `BandwidthOptimization`; the last move of each viewer is in `ServerActor::mMovesSent` | not needed: the compiled definition holds it |
| `ForceSendMotionPacketComponent` | network | request: send the next move however small; a teleport adds it, the send removes it [C] | `ForceSendMotionPacketComponent` | same name |
| `SynchedActorDataComponent` | network | the other actor data items by id, each with its value [C: in actor views] | each item is built from the state that holds it when it is sent | not needed: a second copy of the same state |
| `ProjectileComponent` | projectile | `minecraft:projectile`: its settings, the effects of `on_hit` in their order, the hit being weighed, the piercing level and the hits left, whether it may hit its owner and has left it, who sent it back last, the hit that waits for a punch, the block it is stuck in [C] | `ProjectileComponent`: the settings, `mOnHit` (`ProjectileOnHit`) and the flight (`ProjectileData`); `ProjectileHitSystem` runs the effects. Left: `hurt_owner`, `isolated_physics`, `hit_nearest_passenger`, and the crack of an egg or a bottle, whose particle carries an item number | same name |
| `ActorHeadRotationComponent` | transform | head yaw and its previous value [C] | `ActorHeadRotationComponent`, without the previous value | same name |
| `ActorRotationComponent` | transform | pitch and yaw and their previous values [C: in the views of moving actors] | `ActorRotationComponent`, without the previous values | same name |
| `ActorSetPositionRequestComponent` | transform | request: set the position at the next step: passengers, a firework attached to a glider [C] | `Actor::setPosition`, at once | not needed: nothing waits for a pass |
| `HasTeleportedFlagComponent` | transform | flag: teleported since the last move sent; the move carries it [C] | `HasTeleportedFlagComponent` | same name |
| `MobBodyRotationComponent` | transform | body yaw and its previous value [C] | `MobBodyRotationComponent`, without the previous value | same name |
| `OffsetsComponent` | transform | the height of the position over the feet, then the head, the eyes, the mouth and the breathing point from the feet: aside, up, ahead [C] | `OffsetsComponent` on mobs: the head and the breathing point | same name |
| `StateVectorComponent` | transform | position, previous position and position delta [C: in every movement view] | `StateVectorComponent`; the pipeline's own state vector is `SimulatedStateVector` | same name |
| `TeleportToRequestComponent` | transform | request: teleport at the start of the next movement tick, before the passengers are placed [C] | `Actor::teleport`, at once | not needed: nothing waits for a pass |
| `ActorMovementTickNeededComponent` | travel | flag: takes part in this tick's movement; removed at the end of the tick [C] | emplaced on a driven mount in `ServerNetworkHandlerPlayerTick.cpp` | same name |
| `BoatPaddleComponent` | vehicle | the two paddles of a boat: press and release ticks, row time, force; the row times go out as actor data 13 and 14 [C] | `BoatPaddleComponent`, with what the rider asks of them | same name |
| `PassengerComponent` | vehicle | the vehicle ridden [C] | `PassengerComponent`, by unique id, there while the actor rides | same name |
| `VehicleComponent` | vehicle | the passengers, in the order of their seats [C] | `VehicleComponent`, by unique id, there while it carries some | same name |
| `VehicleInputIntentComponent` | vehicle | the input of the rider in control as its vehicle takes it: which way it steers, the charge of a jump, pitch, yaw, move; removed at the end of the tick [C] | `VehicleInputIntentComponent` on mounts and boats, gone once the travel took it | same name |
| `ActorChunkMoveFlagComponent` | world | per tick: crossed into another chunk; removed at the end of the tick [C] | the actor chunk index is built again each tick | not needed: nothing reads a crossing |
| `BlockSourceComponent` | world | the block access of the entity's dimension [N] | `ServerNetworkHandler::getLevelFor` | not needed: the level of an actor is one call away |
| `ChunkPositionComponent` | world | the chunk the actor is in [C: beside `ActorChunkMoveFlagComponent`] | worked out from the position where the index is built | not needed: the index holds it |
| `DimensionTransitionComponent` | world | a dimension change of an actor or a player in progress: where from, where to [N] | `Actor::mPortalSearch` while the far portal is looked for; the change itself is done at once (`ServerNetworkHandler::changeActorLevel`) | not needed: nothing runs in between |
| `DimensionTypeComponent` | world | the dimension the entity is in [C: in the actor views, next to `StateVectorComponent`] | `DimensionTypeComponent`; `Actor::mWorldId` is Falcon's | same name |
| `LocalConstBlockSourceFactoryComponent` | world | read-only block access for systems [C: in system views] | `Level::peekBlockPtr` | not needed: plumbing of the game's passes |
| `LocalSpatialEntityFetcherFactoryComponent` | world | spatial actor queries for systems [C: in system views] | `forEachActorNear` and `forEachPlayerNear` | not needed: plumbing of the game's passes |
| `PortalCooldownDurationComponent` | world | the portal entered, the cooldown it starts from (300 ticks, 10 for a player), the cooldown left, the time spent in the portal and the time it needs (none, 80 for a player out of creative) [C] | `PortalCooldownDurationComponent`, without the place of the portal | same name |

Nothing in Falcon yet:

- **collision**
  - `CustomSizeUpdateComponent`: a function that works the four points out from the box: the NPC has it [C]. In Falcon: none: nothing asks for the head of an NPC. Not needed.
  - `NeverChangesSizeFlagComponent`: flag: left out of the size pass (hanging actors) [C]. In Falcon: a painting sets its size once. Not needed: nothing resizes them.
  - `ShouldUpdateBoundingBoxRequestComponent`: request: rebuild the box from the definition and the scale, by the size pass; the box grows from the feet, centred on x and z [C]. In Falcon: `MobActor::_markComponentsChanged` stores the new size at once. Not needed: the size changes with the groups only, and the box is built from the position.

- **identity**
  - `ActorTypeComponent`: the numeric actor type with its category bits [C]. In Falcon: the identifier, the class of the actor and its kind tags. Not needed: nothing here is numbered.
  - `PreviousDefinitionsComponent`: the definitions an actor had before a change, for the upgrade of old saves [N]. In Falcon: `MobActor::upgradeDefinition` and the `ActorVersion` of the save. Not needed: the save says it.

- **network**
  - `SetMovingFlagRequestComponent`: request: the actor moved by more than 0.0316 blocks in the tick; the pass after it gives the MOVING flag to the actors that have it and takes it from the others [C]. In Falcon: `ServerActor::updateMovingFlag` does both at the end of the tick. Not needed: the two passes are one there.

- **transform**
  - `InvalidChunkFoundWhileTeleportingFlagComponent`: flag: a teleport met a chunk that is not loaded; three passes of its own use it [N]. In Falcon: an actor sent into an unloaded chunk is saved there and removed (`detachActorIfUnloaded`). Not needed: the actor does not stay in between.
  - `IsBeingTeleportedFlagComponent`: flag beside the request to leave a vehicle: the rider leaves it for a teleport, so its exit place is not looked for [C: read by the ride passes]. In Falcon: the dismount runs, then the teleport. Not needed: nothing runs in between.
  - `MobRotationComponent`: how fast the yaw turns by itself, for the ender dragon; the travel makes it fade, an immobile mob loses it [C]. In Falcon: `EnderDragon` holds it. Not needed: no other mob has it.
  - `MovedOnSpawnComponent`: per tick: a projectile was moved out from its shooter as it spawned, so it is not immobile in that tick; removed at the end of the tick [C]. In Falcon: a projectile is placed before it is added. Not needed: there is no second move.
  - `NeedSetPreviousPositionFlagComponent`: flag: a pass of the normal tick keeps the previous position of these actors (hanging ones, fireworks) [C]. In Falcon: `Actor::keepPreviousPosition` runs for every actor. Not needed: no actor is left out.
  - `PostTickPositionDeltaComponent`: how far the last tick moved the actor, its position less the one before; a teleport clears it [C]. In Falcon: `StateVectorComponent::mPreviousPosition`. Not needed: worked out where it is asked, by the thorns of a berry bush.
  - `PrevPosRotSetThisTickFlagComponent`: flag: the previous position and rotation were already kept this tick, by a pass or by the actor's own code, whichever came first [C]. In Falcon: `Actor::keepPreviousPosition` runs once, at the end of the tick. Not needed: they are kept in one place.

- **world**
  - `DimensionBoundComponent`: `minecraft:dimension_bound`: flag, the actor stays in its dimension [C]. In Falcon: the definition, asked by `changeActorLevel`. Not needed: the definition holds it.
  - `GlobalActorComponent`: flag: added to the level as a global actor: lightning, known to every player of the dimension [C: the flag; N: who is told]. In Falcon: none: lightning is sent to the players in the actor range. To create.
  - `UnloadedChunkTimerComponent`: ticks an actor spent in a chunk that is not loaded, while it is left out of the movement tick [C]. In Falcon: the travel leaves out a mob whose chunk is not loaded; it is saved and removed with the columns around it. Not needed: nothing reads the count.

### Movement and physics

Matches Falcon state:

| Component | Domain | Holds | In Falcon today | Status |
|---|---|---|---|---|
| `ActorInWallDetectionComponent` | collision | how the mob looks for a wall (its breathing point, or the block in front of a shulker), whether it is in one and for how many ticks: it suffocates from the seventh in a row, never under a player [C] | `ActorInWallDetectionComponent` (`mTicksInWall`), present while the breathing point is in a wall; a shulker has no way of its own | same name |
| `BlockCollisionEvaluationQueueComponent` | collision | in the registry, not on an actor: the blocks changed in the tick, whose new shape moves the actors in it; what puts one there was not found [C] |  | to create: Falcon moves nobody out of a block that changes; the next move pushes them out |
| `BlockCollisionsSystem::BlockCollisionResolutionVectorComponent` | collision | per tick: how far a changed block moves the actor, turned into a request for a new position [C] |  | to create with `BlockCollisionEvaluationQueueComponent` |
| `BlockMovementSlowdownAppliedComponent` | collision | per tick: a block slowed the actor: its fall starts again; taken off a wither and a player that flies in creative; removed at the end of the tick [C] | `Actor::makeStuckInBlock` | not needed: the fall starts again where the block slows |
| `BlockMovementSlowdownImmunityComponent` | collision | `minecraft:block_movement_slowdown_immunity`: the webs, the powder snow or the berry bushes that do not slow the mob [J] | `Actor::ignoresMovementSlowdown`, `MobActor::mSlowdownImmuneBlocks`; every block for the wither | not needed: read from the definition by the three blocks |
| `CollidableMobFlagComponent` | collision | flag: `minecraft:is_collidable`: others collide with its box as with a block: boats, a shulker, a happy ghast that holds still [C] | `ActorFlag::Collidable` on mobs, walked by `ServerNetworkHandler::forEachCollidableActor`; a boat does not have it, so nobody can stand on one | not needed: the actor data flag says it, and the client needs that one |
| `CollidableMobNearFlagComponent` | collision | flag: a collidable actor is in reach of the move [C] | `Level::appendCollidableActorBoxes` | not needed: the few collidable actors are walked for each move |
| `CollisionFlagComponent` | collision | flag: the last move was stopped on an axis [C] | `ActorMoveResult::mCollidedX`, `mCollidedY`, `mCollidedZ` | not needed: read where the move is made |
| `InsideBlockComponent` | collision | the last cactus or berry bush the actor was inside, asked for its contact damage on the next tick [C] | `CactusBlock`, `SweetBerryBushBlock` | not needed: the block hurts when the contact finds it |
| `InsideBlockWithPosAndBlockComponent<CactusBlockFlag>` | collision | per tick: the cacti the box overlaps; removed at the end of the tick [C] | `CactusBlock::onActorInside` | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideBlockWithPosAndBlockComponent<EndPortalBlockFlag>` | collision | per tick: the end portals the box overlaps; removed at the end of the tick [C] | `EndPortalBlock::onActorInside` | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideBlockWithPosAndBlockComponent<HoneyBlockFlag>` | collision | per tick: the honey the box overlaps: 0.4 of the sideways speed is left and the fall is held at 0.12, the fall starts again against a side; not in water; removed at the end of the tick [C] | `HoneyBlock::onActorInside`, `PlayerPostTravelSystem` for a player; the particles of the slide are not sent | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideBlockWithPosAndBlockComponent<PowderSnowBlockFlag>` | collision | per tick: the powder snow the box overlaps, which slows, freezes and puts out a fire; removed at the end of the tick [C] | `PowderSnowBlock::onActorInside`; `Actor::mFreezingBlockTick` tells the freezing pass | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideBlockWithPosAndBlockComponent<SweetBerryBushBlockFlag>` | collision | per tick: the berry bushes the box overlaps; a grown one hurts a mob that moves sideways by more than 0.003: a player by its last move, a mob by its motion; removed at the end of the tick [C] | `SweetBerryBushBlock::onActorInside` | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideBlockWithPosAndBlockComponent<WebBlockFlag>` | collision | per tick: the webs the box overlaps; removed at the end of the tick [C] | `CobwebBlock::onActorInside` | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideGenericBlockComponent` | collision | per tick: every other block but air the box overlaps, the box trimmed by 0.001 on every side or one of the actor's own [C] | `BlockContactSystem`, for the blocks that say they hear actors inside | not needed: the walk of `BlockContactSystem` hands each block to its class |
| `InsideSlowingSweetBerryBushBlockComponent` | collision | per tick: a mob or a player is in a berry bush of any age: items, boats and minecarts are not slowed; removed at the end of the tick [C] | `SweetBerryBushBlock::onActorInside` | not needed: asked and answered in the same function |
| `PushActorsRequestComponent` | collision | request: push the actors around, once the move is made [C] | `PushActorsRequestComponent` on players, with the tick and the position it was asked for: Falcon drops a stale one by them; mobs wait in `ServerNetworkHandler::mPostMoveMobPushes` | same name |
| `PushableByBlockComponent` | collision | flag: `minecraft:pushable_by_block`, or the older `minecraft:pushable` with its piston half: a piston moves the actor, and hurts the ones without it [C] | `PistonSystem`, for mobs: it reads the definition; items, boats and minecarts are not moved, nothing is hurt | not needed: read from the definition |
| `PushableByEntityComponent` | collision | `minecraft:pushable_by_entity`, or the older `minecraft:pushable`: its presets and the tick of its last sound; an actor without it pushes the others and is not pushed [C] | `PushableByEntityPresets`, compiled with the definition, `MobActor::getPushPresets` | not needed: read from the definition |
| `PushedByComponent` | collision | per tick: the last actor that pushed it, for `minecraft:behavior.target_when_pushed` [C] | `PushedByComponent` (`mPusherId`), on mobs; cleared after the goals | same name |
| `WasOnGroundFlagComponent` | collision | flag: on the ground before the last move, to tell a landing: a mob with frost walker boots, a trail, the ticks without an action [C] | each reader compares before and after its move; only a player freezes water under its boots | not needed: no pass reads it after the move |
| `FallDamageResultComponent` | combat | per tick: the fall that hurt and where it ended, for telemetry and the checks of a player's move; removed at the end of the tick [C] | `Actor::computeFallDamage` | not needed: the landing hurts at once |
| `MobIsSuffocatingFlagComponent` | combat | flag: in a wall for long enough: hurt by 2 in the same tick [C] | `ServerNetworkHandler::_suffocates` | not needed: asked and answered in the same tick |
| `PostImpulseFallDamagePreventionComponent` | combat | where a wind burst threw the player from, or a mace smash stopped it, and the ticks since: only a fall below that height hurts; it ends on a landing higher up, a swim or a teleport, and after 40 ticks on the first landing, climb, glide, ride or bath [C] | `PostImpulseFallDamagePreventionComponent` (`mStartHeight`, `mTicks`), `PostImpulseFallDamageSystem`; `MaceItem` starts it with a smash and ends it with wind burst | same name |
| `AntiCheatRewindFlagComponent` | input | flag: this actor is being replayed after a correction: the passes that must run once leave it out [C] |  | not needed: Falcon's server corrects the client and never replays an input itself |
| `ClientAcceptanceThresholdsComponent` | input | how far the server accepts the client's position [N] | Movement/Components/`ClientAcceptanceThresholdsComponent.h` (`mBudget`, `mCooldown`) | same name, not in the registry: `PlayerMovementValidator` holds it, which clears it with its own state |
| `MoveInputComponent` | input | the keys of this input and of the last one, the move vector as sent and once scaled by the sneak, the camera's directions [C] | a `PlayerMovementRegistry` pool for one input; what scripts read of it is `ServerPlayer::mInputState` | same name, not in the registry: it lives as long as the input |
| `MovementAbilitiesComponent` | input | a copy of the abilities the move reads: flying, may fly, creative, operator commands, no clip, world builder and the two flying speeds [C] | a `PlayerMovementRegistry` pool for one input, with what the input asks for: gliding, swimming, sprinting | same name, not in the registry: it lives as long as the input |
| `PlayerInputRequestComponent` | input | per tick: an input to play, with the state it starts from: flying, gliding, creative, whether the player can stand; removed at the end of the tick [C] | the input itself, from `ServerPlayerMovementComponent::takeNext`, and the pools of `PlayerMovementRegistry` | not needed: handed from one function to the next |
| `PlayerMovementSettingsComponent` | input | the level's movement settings, sent when a player joins: who has authority, how many ticks the client keeps to replay [C] | `PropertiesSettings` movement settings | not needed: read from the properties |
| `ReplayStateComponent` | input | the tick a player's movement is at, its history and what compares the client's position with the server's [C] | `ServerPlayerMovementComponent::lastProcessedTick`, `PlayerMovementValidator` | not needed: the validator compares, and Falcon keeps no history because it never replays |
| `ReplayStateTrackerComponent` | input | how far an actor's own replay is, for the passes that run in it [C] |  | not needed: Falcon's server never replays |
| `ServerCatchupMovementTrackerComponent` | input | on a player that catches up several inputs in a tick: where it began, to look for solid mobs along the whole way [C] | `ServerNetworkHandler::mPlayerMovementCatchup` lists the players that catch up | not needed: each input looks for the solid mobs on its own way |
| `ServerPlayerCurrentMovementComponent` | input | per tick: the input played this tick; removed at the end of the tick [C] | the packet `ServerPlayerMovementComponent::takeNext` returns | not needed: handed from one function to the next |
| `ServerPlayerMovementComponent` | input | the inputs of a player that wait to be played, with the ticks it may still play [C] | `ServerPlayer::mMovementInputs` (class `ServerPlayerMovementComponent`) | same name, not in the registry: a queue with its own rules, not a plain state |
| `SneakingComponent` | input | how much of its input a player that sneaks or crawls keeps: 0.3 and 0.15 per level of swift sneak, 1 at most, worked out from the flags of the tick before [C] | `SneakingComponent`; that a player sneaks is `ActorFlag::Sneaking` | same name |
| `ActorHeadInWaterFlagComponent` | travel | flag: the eyes are under water this tick [C] | `MobActor::isHeadInWater`, `ServerPlayer`'s own probe | not needed: read at most twice a tick, looked up where it is read |
| `ActorHeadWasInWaterFlagComponent` | travel | flag: the eyes were under water last tick, only read by the splash pass [C] | the same, on players only: a mob makes no sound with its head | same name |
| `ActorIsImmobileFlagComponent` | travel | flag: held still by its class: a panda while it sits down or gets up, a player changing dimension [C] | `MobActor::isImmobile` | not needed: the class answers; a panda's six ticks of getting up are not held |
| `AirSpeedComponent` | travel | how much a mob gains of its wish in the air: minecraft:flying_speed, 0.02 without it, 15 times as much for a wither that dives [C] | `PhysicsComponent::mAirSpeed`, from the definition; `WitherActor::getPhysics` for the dive | not needed: read where the travel uses it |
| `ApplyGravityComponent` | travel | gravity applies [N] | `PhysicsComponent::mHasGravity` | not needed: asked of the definition and the navigation by the travel |
| `ApplyRestitutionComponent` | travel | the velocity a collision hands back this tick: bounciness, slime and beds [C] | `RestitutionSystem`, `ActorMovementSystem::_bounce` | not needed: worked out and added in the same function |
| `AutoClimbTravelFlagComponent` | travel | flag: pushed up a ladder or a vine this tick: no gravity, no vertical drag [C] | `PlayerMovementRegistry` pool (`climbing`; `scaffoldDescend` is Falcon's own); a mob's is `MobTravel` | same name, not in the registry: it lives as long as the input |
| `AutoStepRequestFlagComponent` | travel | per tick: a step up is asked; removed at the end of the tick [C] | `ActorCollisionSystem::move` | not needed: the step is tried in the same function |
| `BlockClimberComponent` | travel | `minecraft:block_climber` [J] | `PhysicsComponent::mBlockClimber`, for `BlockClimberSystem` | not needed: read from the definition |
| `BounceComponent` | travel | per tick: the block an actor bounced on, for the bounce events of players [C] | `BlockBehavior::getLandingBounce` | not needed: only telemetry reads it |
| `BuoyancyComponent` | travel | `minecraft:buoyant`: its settings and the phase of its waves [C] | the settings stay with the definition (`PhysicsComponent::mBuoyancy`) | same name |
| `BuoyancyFloatRequestComponent` | travel | per tick: float request; removed at the end of the tick [C] | `BuoyancyContact`, worked out by the travel that reads it | not needed: asked and answered in the same function |
| `CanClimbComponent` | travel | `minecraft:can_climb` [J] | `PhysicsComponent::mClimbsLadders` | not needed: read from the definition |
| `CanStandOnPowderSnowComponent` | travel | `minecraft:can_stand_on_powder_snow` [J] | `Actor::canStandOnPowderSnow` | not needed: read from the definition where a shape or a path asks |
| `CanStandOnPowderSnowFromEquipmentComponent` | travel | walks on powder snow thanks to leather boots; written when the armor changes [C] | `Actor::canStandOnPowderSnow` overrides | not needed: the boots are looked at in the same place |
| `CurrentlyStandingOnBlockComponent` | travel | the block under the feet, only read by the step sounds [C] | `ServerPlayer::mSupportingBlock` serves another purpose | to create with the step sounds: Falcon sends none, and whether the client plays them alone is not known |
| `DiscardFrictionFlagComponent` | travel | flag: the ground's friction is left out, as in the air: `behavior.jump_around_target` sets it for its jump [C] |  | same name |
| `ElytraFlightTimeTicksComponent` | travel | the tick a player's glide began on: the sculk sensors hear it every tenth tick from there [C] | on a gliding player; `ElytraItem::tickGliding` also wears the elytra by it | same name |
| `FrictionModifierOverrideComponent` | travel | per tick: a friction modifier in place of the attribute's, set by the player's movement; removed at the end of the tick [C] | `PhysicsComponent::mFrictionModifier` | not needed: no mob gets one; its value for a player was not read |
| `GlidingTravelFlagComponent` | travel | flag: gliding travel this tick: the pass that moves the actor [C] | `MovementAbilitiesComponent::gliding`, `GlideMoveSystem` | not needed: a branch of the travel |
| `GroundTravelFlagComponent` | travel | flag: ground travel this tick: the pass that moves the actor [C] | `MobTravel::mGrounded` for mobs, `GroundTravelSystem` for players | not needed: a branch of the travel |
| `ImmuneToLavaDragComponent` | travel | flag: lava does not slow it: the magma cube [C] | `PhysicsComponent::mIgnoresLava` | not needed: the class answers |
| `InsideBubbleColumnBlockComponent` | travel | per tick: in a bubble column; removed at the end of the tick [C] | `BubbleColumnMovementSystem` | not needed: asked and answered in the same function |
| `IsHorizontalPoseFlagComponent` | travel | flag: the player lies, as it swims, crawls or glides; the height of its eyes reads it [N] | `UpdateHorizontalPoseSystem`, `PlayerPoseComponent::mHeight` | not needed: worked out where the height is |
| `JumpTicksComponent` | travel | the ticks a drawn hop has run, up to its duration [C] | present on a rabbit while its viewers draw the hop | same name |
| `LavaTravelFlagComponent` | travel | flag: lava travel this tick: the pass that moves the actor [C] | `MobTravel::mInLava` for mobs, the pipeline's `LiquidTravelFlagComponent::lava` for players | not needed: a branch of the travel |
| `LiquidTravelFlagComponent` | travel | flag: liquid travel this tick: the pass that moves the actor [C] | `MobTravel` for mobs, a `PlayerMovementRegistry` pool for players | not needed for mobs: a branch of the travel; same name for players, not in the registry |
| `MaxAutoStepComponent` | travel | how high the actor climbs without a jump [C] | on the mobs whose definition makes it vary; the others read `PhysicsComponent::mStepHeight` | same name |
| `MobIsJumpingFlagComponent` | travel | flag: a jump was asked for the next travel [C] | `MobIsJumpingFlagComponent` | same name |
| `MobJumpComponent` | travel | jump state of a mob: the position of its last jump, the delay before the next [C] | `MobJumpComponent` (`mNoJumpDelay`); the player still has `ServerPlayer::mJumpDelay`, the pipeline's `StateVectorComponent::jumpDelay` | same name |
| `MobTravelComponent` | travel | travel inputs of a mob: the wish relative to its yaw, the speed of its medium, the position before the move, the friction under it [C] | `MobTravel`, local to the travel (`MobTravelSystem`) | not needed: `MobTravel` lives as long as the travel that fills and reads it |
| `MoveRequestComponent` | travel | per tick: the move asked this tick; removed at the end of the tick [C] | `ActorMoveResult`, local to the travel | not needed: the move is asked and made in the same function |
| `MoveTowardsClosestSpaceFlagComponent` | travel | per tick: pushed to the closest free space, for physics with `push_towards_closest_space`: the player alone in vanilla [C] | `MoveTowardsClosestSpaceSystem` | not needed: asked and answered in the same function |
| `MovementAttributesComponent` | travel | a copy of the movement attributes for the travel passes: speeds, friction and air drag modifiers, jump strength [N] | `AttributesComponent`; the modifiers in `PhysicsComponent` | not needed: the travel reads the attributes and the definition themselves |
| `MovementEffectsComponent` | travel | the boosts a player moves with, by type: a rocket while gliding, a dolphin, a geyser; each has the ticks it still lasts, counted down after the movement, and the client tick it began on [C] | `MovementEffectsComponent`: the first and the last boosted client ticks; `ServerPlayer::startMovementEffect` sends them | same name |
| `MovementSpeedComponent` | travel | the speed the mob's controls ask for [C] | `MovementSpeedComponent` (`mSpeed`) | same name |
| `PhysicsComponent` | travel | `minecraft:physics`: gravity and collision [J] | Falcon's `PhysicsComponent`, built on each call by `getPhysics` with more fields | same name, not in the registry |
| `PlayerFlyingTravelComponent` | travel | there while a player flies: the pass that moves it, with the friction and the height it keeps [C] | `PlayerFlightSystem`, `PlayerFlightDragSystem` | not needed: a branch of the travel |
| `SkipNormalTickComponent` | travel | per tick: skip the normal tick: a player that is loading or has no input to play; removed at the end of the tick [C] | the player's tick returns early; `ServerActor::isDrawnByPlugin` is Falcon's own | not needed: an early return |
| `StandOnSpeedAlteringBlockFlagComponent` | travel | per tick: standing on slime or honey, which slow the walk; removed at the end of the tick [C] | `MobTravelSystem::_slowOnSoftGround`, `PlayerTravelComponent::standsOnSlowingBlock` | not needed: asked and answered in the same function |
| `SwiftSneakEnchantComponent` | travel | the swift sneak level of the leggings, written when the armor changes [C] | the leggings themselves, looked at by `MovementInputSystem` | not needed: a copy of the equipment |
| `SwimAmountComponent` | travel | how far a player is into its swimming or crawling pose, a tenth a tick from 0 to 1, and the value before [C] | `SwimAmountComponent` | same name |
| `UpdateWaterStateRequestComponent` | travel | per tick: the liquids found around the actor, lava before water; removed at the end of the tick [C] | `LiquidContact`, sensed once by the travel of a mob and by `MovementHandler::tickFluidEffects` | not needed: handed from one function to the next |
| `WallClimbingComponent` | travel | climbs walls (spiders) [N] | `PhysicsComponent::mClimbsWalls`, while the path has the mob against a wall | not needed: read from the navigation |
| `WaterMovementComponent` | travel | `minecraft:water_movement`: `drag_factor` [J] | `PhysicsComponent::mWaterDrag` | not needed: read from the definition |
| `WaterTravelFlagComponent` | travel | flag: water travel this tick: the pass that moves the actor [C] | `MobTravel::mInWater` for mobs, a `PlayerMovementRegistry` pool for players (an `active` bool where the game has an empty flag) | not needed for mobs: a branch of the travel; same name for players, not in the registry |
| `GameEventMovementTrackingComponent` | world | `minecraft:game_event_movement_tracking`, and what the movement has added up to: the next flap, the last position, the distance and the next step [C] | `GameEventMovementTrackingComponent`, from the first tick tracked; it points at the settings of the type (`MovementTracking`) instead of copying them | same name |

Nothing in Falcon yet:

- **collision**
  - `AxisAlignedComponent`: flag: `minecraft:rotation_axis_aligned`: the yaw goes to the nearest quarter turn [C]. Not needed: `ActorFlag::RotationAxisAligned`, kept by `MobActor::_tickBodyControl`.
  - `CustomDepenetrationMagnitudeComponent`: how far a solid actor pushes out of its box in a tick, in place of 0.1: a boat 0.1 sideways and 2 upwards [C]. To create with `IsSolidMobComponent`.
  - `DepenetrationComponent`: whether the last moves were inside a shape: two in a row and the actor is no longer pushed out; whether it never is, always is, or is pushed to the closest space instead [C]. Same name, on players and, while they are inside a shape, on mobs.
  - `IgnoresEntityInsideFlagComponent`: per tick: a spectator: no block it is inside does anything, portals included; removed at the end of the tick [C]. Not needed: `BlockContactSystem` leaves spectators out.
  - `InsideBlockWithPosComponent<WaterlilyBlockFlag>`: per tick: the lily pads a boat overlaps: each halves its motion and is broken; removed at the end of the tick [C]. Not needed: `WaterlilyBlock::onActorInside`.
  - `InsideOnewayBlockComponent`: per tick: the shapes of the doors, trapdoors and fence gates (block tag `one_way_collidable`) the box is inside, added to `DepenetrationComponent` until it leaves them: it walks out of them freely and not back in; removed at the end of the tick [C]. To create: a door shut on somebody still pushes them out in Falcon; whether the client pushes on the first tick, before it knows the shape, was not read, and a player's move depends on it.
  - `IsSolidMobComponent`: an actor with `minecraft:is_collidable` or `minecraft:is_stackable`: which of the two, and how far it pushes out of its box in a tick, 0.1 by default [C]. To create: Falcon pushes out of such a box as out of a block; how the client mixes the two for a player was not read.
  - `IsSolidMobNearbyComponent`: the solid actors around, looked for before the move [C]. To create with `IsSolidMobComponent`.
  - `RewindCollisionShapesComponent`: per tick: the shapes and the box of a past tick, in place of today's for a move played again within 2 blocks of it; removed at the end of the tick [C]. Not needed: the server plays no move again.
  - `VerticalCollisionFlagComponent`: flag: the last move was stopped up or down [C]. Not needed: `ActorMoveResult::mCollidedY`, read where the move is made.

- **combat**
  - `CurrentlyImmuneToFallDamageComponent`: flag: the fall ends without a landing: no damage, no event, nothing trampled; a fox has it from its pounce to the ground [C]. Same name.
  - `CushionSurvivalComponent`: the ticks before a cushion looks again for the block that holds it: at once, then every 80 to 120 [C]. Same name.
  - `GlidingCollisionDamageComponent`: the damage of a glide into a wall: ten times the sideways speed lost, less 3 [C]. Same name, on players: no mob glides.

- **input**
  - `ReplayStateLenderFlagComponent`: flag: a player that rides lent its replay state to the vehicle for the tick [C]. Not needed: the vehicle's positions are checked with the rider's inputs (`RideControlSystem`, `BoatActor`).
  - `VerticalMovementActionComponent`: `minecraft:vertical_movement_action`: how fast the up and down keys move a mount that flies, 0.5 without a value [J]. To create with the travel of ridden mounts: Falcon tells the client a mount has it, but flies it by constants of its own (`RideControlSystem`).

- **player**
  - `ItemInUseTicksDuringMovementComponent`: the ticks left of the item in use as the movement counts them, one per input played instead of one per server tick [C]. Not needed: only the client's own replay needs a second count; `ItemInUseComponent` has the tick the use began on.

- **transform**
  - `EntityRotationAlwaysFollowsHeadComponent`: `minecraft:entity_rotation_always_follows_head`: after the look control the yaw takes the head's; no vanilla mob has it [C]. Not needed: `MobActor::DefinitionPhysics`, read before the body control.
  - `VanillaOffsetComponent`: offset between the feet and the position [N]. Not needed: `getBaseOffset`, added when a position is sent.

- **travel**
  - `AirTravelFlagComponent`: flag: air travel this tick: the pass that moves the actor [C]. Not needed: a branch of the travel.
  - `BounceGravityCorrectionComponent`: the gravity of the part of the tick left after a bounce [C]. Not needed: `RestitutionSystem::correctedGravity`.
  - `CanAlwaysAutoStepFlagComponent`: flag: steps up without standing: an actor that floats and has `can_auto_step_from_liquid` (horses, sulfur cubes) [C]. Not needed: the travel works it out where it moves the actor.
  - `CanStandOnBrittleIceComponent`: `minecraft:can_stand_on_brittle_ice` [J]. Not needed: `BrittleIceBlock` reads the definition.
  - `ClimbingLadderBlockComponent`: the ladder being climbed, only read by the step sounds and the camera [C]. To create with the step sounds, which Falcon does not send.
  - `FallFlyTicksComponent`: the ticks a glide has lasted, 0 off it: from the eleventh on, the jump key lifts a creative player and stops the glide of the others; it also times the wear of the elytra [C]. Same name; the wear follows `ElytraFlightTimeTicksComponent`, which goes on without the movement simulation.
  - `FlopVelocityFactorComponent`: how high and how far a water animal throws itself on land: 0.5 and 0.2, a tadpole 0.8 and 0.1 [C]. Not needed: `MobFlop`.
  - `HasAutoSteppedComponent`: flag: a step was climbed: the move goes out to every viewer at once [C]. Same name.
  - `IsNearDolphinsFlagComponent`: flag: the search found a dolphin; the boost starts and the flag goes in the same tick [C]. Not needed: `DolphinBoostSystem` starts the boost where it finds it.
  - `ItemUseSlowdownModifierComponent`: per tick: how much of the input the item in use leaves; removed at the end of the tick [C]. Not needed: the move vector the client sends is already slowed.
  - `JumpFromGroundRequestComponent`: per tick: jump from the ground; removed at the end of the tick [C]. Not needed: `MobTravelSystem::_jump` jumps where it finds it out.
  - `LavaSlimeJumpRequestComponent`: per tick: jump of a magma cube, 0.42 and 0.1 per size; removed at the end of the tick [C]. Not needed: `MobActor::getJumpPower` gives each kind its power.
  - `LevitateTravelFlagComponent`: flag: levitating travel this tick [C]. Not needed: a branch of the travel.
  - `MobAllowStandSlidingFlagComponent`: flag: a rearing horse that may still slide, once its jump is charged [N]. Not needed: the horse answers `MobActor::isImmobile`.
  - `MobIsImmobileFlagComponent`: per tick: no health, held still, or a horse that rears; its jump, wish and motion are cleared and it does not travel; removed at the end of the tick [C]. Not needed: `MobActor::isImmobile`, asked by the travel.
  - `OtherJumpRequestComponent`: per tick: the jump of any mob but a player, a squid and a magma cube; removed at the end of the tick [C]. Not needed: `MobActor::getJumpPower` gives each kind its power.
  - `PermanentSkipMobAiStepComponent`: flag: one class of actor never runs the AI step [C]. Not needed: the class overrides its tick.
  - `PermanentSkipMobTravelComponent`: flag: never travels: the shulker and the agent [C]. Not needed: `ShulkerActor::tickMovement`.
  - `PermanentSkipNormalTickComponent`: flag: never runs the normal tick: paintings, leash knots, falling blocks [C]. Not needed: their classes override their tick.
  - `PlayerPreMobTravelComponent`: where a player was before its travel, for the distances of the movement statistics [C]. Not needed: telemetry only; the food spent is worked out from the move itself.
  - `ScanForDolphinFlagComponent`: flag: the timer ran out, look for a dolphin within five blocks of the player's box this tick [C]. Not needed: `DolphinBoostSystem` looks at once.
  - `ScanForDolphinTimerComponent`: the swimming ticks left before the next look for a dolphin, from 60 [C]. Same name.
  - `SkipAiStepComponent`: per tick: skip the AI step: a player with no input to play; removed at the end of the tick [C]. Not needed: a player moves only by its inputs.
  - `SkipMobTravelComponent`: per tick: no travel: a sleeping villager, a player with no input to play this tick; removed at the end of the tick [C]. Not needed: `VillagerV2Actor::tickMovement`; a player moves only by its inputs.
  - `SlimeWasOnGroundPreNormalTickComponent`: per tick: whether a slime stood on the ground before its tick, to tell its landings and its hops; removed at the end of the tick [C]. Not needed: `AbstractSlimeActor::tick` compares before and after.
  - `SoulSpeedEnchantFlagComponent`: flag: boots with soul speed: soul sand does not slow the walk, and it adds to the movement attribute there [C]. Not needed: the travel looks at the boots.
  - `SquidJumpRequestComponent`: per tick: jump of a squid, power 0.2; removed at the end of the tick [C]. Not needed: `MobActor::getJumpPower` gives each kind its power, and no goal makes a squid jump.
  - `StandOnOtherBlockFlagComponent`: per tick: standing on a block that does not slow the walk; removed at the end of the tick [C]. Not needed: only the counterpart of `StandOnSpeedAlteringBlockFlagComponent`.
  - `StopMovementRequestComponent`: request: the client's own movement is refused: the actor stops where the server has it [N]. Not needed: `ClientAcceptanceSystem`.
  - `SwimSpeedMultiplierComponent`: multiplies the speed in water above 1; only players get one [C]. Not needed: `WaterTravelSystem`.
  - `TriggerJumpRequestComponent`: per tick: the jump or the dash a rider charged on its mount; removed at the end of the tick [C]. Not needed: `RideControlSystem` makes the mount jump.
  - `UsesMobTravelComponent`: flag: a mob that runs the shared travel [C]. Not needed: every `MobActor` does, the others override `tickMovement`.
  - `VariableMaxAutoStepComponent`: `minecraft:variable_max_auto_step`: the step by itself, under its rider's control and on a block that holds the jumps back [C]. Not needed: `MobActor::DefinitionPhysics`, read by `MobActor::_updateMaxAutoStep`.
  - `WalkDistComponent`: the distance walked, now and the tick before [C]. Not needed: only the client draws with it: the bob of the camera and the animations.
  - `WasInLavaFlagComponent`: flag: in lava as the last movement tick started; going in tells the sculk sensors [C]. Same name, on players and mobs.
  - `WasInWaterFlagComponent`: flag: in water as the last movement tick started, never in a boat; going in splashes [C]. Same name, on players and mobs: an item, a boat or a projectile mostly goes in with its breathing point under, which is silent.
  - `WaterSplashEffectRequestComponent`: per tick: a splash, or a head that goes under or comes up in its place [C]. Not needed: `LiquidSplashSystem` plays the sound where it finds it out.
  - `WaterWalkSpeedEnchantComponent`: the depth strider level of the boots [C]. Not needed: the travel looks at the boots of a mob in water.

- **world**
  - `BlockPosTrackerComponent`: the block stood on and whether the actor was on the ground, so that a block hears a step on it and off it once [C]. Not needed: `ScriptApi` keeps the pack block each actor stands on; the game's own blocks are told on each tick.
  - `PostSplashGameEventRequestComponent`: per tick: the splash game event alone, for an actor that goes into lava [C]. Not needed: `LiquidSplashSystem` posts it at once.

### Player

Matches Falcon state:

| Component | Domain | Holds | In Falcon today | Status |
|---|---|---|---|---|
| `RiptideTridentSpinAttackComponent` | combat | request: the level of the trident just released; the same tick pushes the player and starts the spin [C] | `TridentItem::applyRiptide`, at once; the ticks of the spin are `ServerPlayer::mSpinAttackTicks` | not needed: nothing waits for a pass |
| `ShieldFlickerComponent` | combat | the flicker of the shield of the wither, drawn with its overlay and swell [C] | the client draws it; the shield of a player has no component of its own: `ServerPlayer::tickShield` | not needed: drawing only |
| `SpinAttackResultsComponent` | combat | per tick: the mobs in the box of the spin, one block larger than the player; the hits and the bounce read it [C] | `ServerPlayer::tickSpinAttack` lists them and hits them in one go | not needed: a list between two passes |
| `ClientInputLockComponent` | input | the inputs /inputpermission locked, one bit per category, and what they come to: movement also locks the jump, the sneak, the mount and the dismount [C] | `ClientInputLockComponent`; the replay plays none of the walking, jumping and sneaking locked, the client alone minds the camera, the mount and the dismount | same name |
| `ControlSchemeComponent` | input | how the keys of a player move it under its camera: 0 to 4, sent to the client when it changes [C] | `ControlSchemeComponent`; `/camera`, `/controlscheme` and scripts set it | same name |
| `PlayerActionComponent` | input | the actions the keys of this tick start and stop: sprint, sneak, swim, glide, crawl, fly, jump [C] | the flags of the `PlayerAuthInputPacket`, read where each action starts or stops | not needed: the packet carries them |
| `PlayerInputModeComponent` | input | the device of the last input: mouse, touch or gamepad [C] | `ServerPlayer::mInputState.mInputMode`; the flight reads the packet's | not needed: only scripts and plugins read it between two inputs, with the rest of `InputState` |
| `ServerPlayerComponent` | kind | flag: server player [N] | every player here is a server one: `PlayerComponent` | not needed: the same entities as `PlayerComponent` |
| `SimulatedPlayerFlagComponent` | kind | flag: gametest simulated player, for the systems that move it without a client [C] | `ServerPlayer::isSimulated`, true when it has its controller (`mSimulated`) | not needed: the controller says it |
| `ServerPlayerMovementSyncComponent` | network | what the client says it plays its movement with: its flags, its box, nine attributes and whether it flies; the next tick sends it again whatever differs from the server's, then removes it [C] |  | to create: Falcon does not read that packet. Answering before the use of an item is known would stop the use, so it has to wait for the item uses as the game does |
| `AbilitiesComponent` | player | the abilities in layers, the top one that sets an ability wins: base, spectator, loading screen and others [C] | `AbilitiesComponent`: the flight, the flight a plugin allows and the flying speed; `LoginHandler::buildAbilities` works the other abilities out from the game mode and the operator status | same name |
| `AbilitiesDirtyComponent` | player | flag: abilities changed and must be sent [N] | `ServerNetworkHandler` sends the abilities where it changes them | not needed: nothing waits for a pass |
| `AbilitiesRequestComponent` | player | request: the client asked for an ability change [N] | the `RequestAbility` handler checks and sets the flight at once | not needed: nothing waits for a pass |
| `ActorGameTypeComponent` | player | the game mode [C] | `ActorGameTypeComponent` | same name |
| `ActorItemCooldownsComponent` | player | by category, always with a namespace: the ticks left and the whole duration, all counted down each tick [C] | `ActorItemCooldownsComponent`, with the tick each category ends on | same name |
| `ArmorFlyEnabledFlagComponent` | player | flag: the worn chest piece allows gliding; the start and the end of a glide read it [C] | `ElytraItem::tickGliding` reads the chest piece itself | not needed: a copy of the equipment |
| `ArmorVisibilityChangeRequestComponent` | player | request: the client hides or shows its armor; the next pass sets the synched flag [C] | `InventoryHandler::setArmorHidden`, with the packet; `tickHiddenArmor` hides it again some time after a hit | not needed: nothing waits for a pass |
| `BrushEffectsCooldownComponent` | player | the tick brushing sounds and shows again after, eight past the last time [C] | `BrushEffectsCooldownComponent` | same name |
| `ExhaustionComponent` | player | `minecraft:exhaustion_values`: what healing, a jump, a sprint jump, mining, an attack, a block walked, sprinted or swum and a lunge cost; its damage value is read by nothing [C] | `ExhaustionComponent`; the exhaustion itself is an attribute | same name |
| `FogCommandComponent` | player | the /fog stack [N] | `FogCommandComponent`, `ServerPlayer::getFogStack` | same name |
| `GainedRaidOmenAtPositionComponent` | player | where the raid omen was gained; the raid takes it and removes the component [C] | `GainedRaidOmenAtPositionComponent` | same name |
| `IsShowingCreditsFlagComponent` | player | flag: watching the end credits [C] | `IsShowingCreditsFlagComponent` | same name |
| `ItemInUseComponent` | player | the item in use and its ticks left; there only while it is used [C] | `ItemInUseComponent`: the item, its slot and hand and the tick it started on; always there, the `UsingItem` flag says whether it is used | same name |
| `LoadingStateComponent` | player | how far the client's own loading is [C] | the steps of a login are `ServerPlayer::mLoginState` | not needed: client only |
| `PermissionFlyFlagComponent` | player | flag: may fly by permission [N] | `ServerPlayer::canToggleFlight`, from the game mode and the plugin's choice | not needed: a copy of the mayfly ability |
| `PlayerChangeDimensionRequestComponent` | player | request: change dimension; one of its systems makes a rider leave its vehicle [C] | `ServerNetworkHandler::changePlayerLevel`, at once | not needed: nothing waits for a pass |
| `PlayerDestroyProgressCacheComponent` | player | the last block dug and the item in hand, with the hardness and whether the item harvests it: they are not worked out again while neither changes [C] | `calculateBreakSeconds` in `BlockActionHandler.cpp` works them out each tick; the progress of the break is in `ServerPlayer` | not needed: a cache, no state |
| `PlayerIsSleepingFlagComponent` | player | flag: sleeping [C] | `PlayerIsSleepingFlagComponent` | same name |
| `ServerPlayerInitialLoadingComponent` | player | flag: the loading screen of the login is up; unlike the others it follows no dimension change [C] | `ServerPlayer::mLoginState`; the screen of a dimension change is `isAwaitingDimensionAck` | not needed: a step of `mLoginState` |
| `ServerPlayerTeleportingFlagComponent` | player | flag: teleported, the chunk of the destination not there yet [N] | `ServerPlayerTeleportingFlagComponent`: the client did not acknowledge the teleport yet | same name |
| `SleepCounterComponent` | player | ticks asleep up to 100, now and before; awake it goes on to 110 for the fade of the screen, then 0 [C] | `SleepCounterComponent`, asleep only | same name |
| `UnlockedRecipesServerComponent` | player | the unlocked recipes [N] | `UnlockedRecipesServerComponent::mUnlocks` (`PlayerRecipeUnlocks`) | same name |
| `UserEntityIdentifierComponent` | player | the network id, the uuid, the xuid and the other ids of the account [N] | `UserEntityIdentifierComponent`; the network id is the key of the session | same name |
| `WardenSpawnTrackerComponent` | player | the warning level, the ticks before it may rise again (200) and before it falls (12000) [C] | `WardenSpawnTrackerComponent::mTracker` | same name |

Nothing in Falcon yet:

- **input**
  - `ControlSchemeSetByCommandComponent`: flag: /controlscheme chose the scheme: a new camera that allows it keeps it, another brings its own and removes the flag [C]. Same name.
  - `PlayerInteractionModelComponent`: how a touch player aims: at the finger, at a crosshair or as before [C]. Not needed: only the client's picking and its boat paddles read it, and the paddles are sent.

- **network**
  - `PlayerPositionModeComponent`: how the next position is sent: normal, respawn, teleport or the head alone [C]. Not needed: `ServerPlayer` sends a teleport at once, with its mode.

- **player**
  - `ItemStackNetManagerEnabledComponent`: flag: server-authoritative inventory on [N]. Not needed: always on in Falcon.
  - `PlayerDimensionTransferSaveSuspensionComponent`: flag: the player is not saved during a dimension change [N]. Not needed: Falcon changes dimension between two saves.
  - `PlayerSaveSuspensionComponent`: flag: the saves of the player are held [N]. Not needed: nothing in Falcon holds them.
  - `ServerPlayerInteractComponent`: the interactions held until the movement of their tick is replayed [N]. Not needed: Falcon handles them as they come.
  - `ServerPlayerInventoryTransactionComponent`: the item transactions held until the movement of their tick is replayed [N]. Not needed: Falcon handles them as they come.
  - `ShouldAwardWhoNeedsRocketsAchievementFlagComponent`: flag: thrown up by wind and not landed yet, for an achievement [N]. Not needed: Falcon does not award that one.
  - `ShouldStopEmotingRequestComponent`: request: the local player stops its emote as it moves, telemetry included [C]. Not needed: client only.
  - `SkipPlayerTickSystemFlagComponent`: flag: the movement replay already ticked this player [N]. Not needed: one function ticks a player, once.

### Combat, effects, AI, projectiles and vehicles

Matches Falcon state:

| Component | Domain | Holds | In Falcon today | Status |
|---|---|---|---|---|
| `AdmireItemComponent` | ai | `minecraft:admire_item` [J] | `AdmireItemComponent` (`mAdmiration`, a `MobAdmiration`), present on a mob that admires or barters | same name |
| `AgeableComponent` | ai | `minecraft:ageable`: the age, negative while the mob grows, and whether a golden dandelion paused it [C] | `AgeableComponent` (`mAgeTicks`, which counts up, `mPaused`) | same name |
| `AmbientSoundServerComponent` | ai | `minecraft:ambient_sound_interval`: the events with a condition, copied from the definition, and the ticks before the server names the event again; the client plays the sounds on its own [C] | `AmbientSoundServerComponent` (`mSource`, `mEvent`, `mTicks`), run by `MobAmbientSounds` | same name |
| `AngerLevelComponent` | ai | `minecraft:anger_level`: how angry the mob is at each actor that disturbed it, highest first, the level `query.anger_level` reads and the next tick it goes down [C] | `AngerLevelComponent` (`mAngerLevel`, a `MobAngerLevel`), present on a mob something disturbed | same name |
| `AngryComponent` | ai | `minecraft:angry`: the ticks of anger left, whether it already called the others, the tick of its next sound; the rest is copied from the definition [C] | `AngryComponent` (`mSource`, `mDuration`, `mHasBroadcast`, `mNextSoundTick`), run by `MobAnger` | same name |
| `BarterComponent` | ai | `minecraft:barter` [J] | piglin bartering | to create |
| `BreakBlocksComponent` | ai | `minecraft:break_blocks`: the blocks, copied from the definition [C] | `PathOptions::mBreakableBlocks`, for the paths and for `MobActor::_tickBreakBlocks` | not needed: it holds nothing that changes |
| `BreakDoorAnnotationComponent` | ai | `minecraft:annotation.break_door`: the time and the difficulty, copied from the definition, the target, the ticks spent, the door and the point of the path [C] | `BreakDoorAnnotationComponent` (`mTargetId`, `mElapsedTicks`, `mDoor`, `mHasDoor`, `mPoint`), run by `DoorAnnotations`; the settings are in `PathOptions` | same name |
| `BreedableComponent` | ai | `minecraft:breedable`: the love time, the cooldown, the cooldown a breeding sets, the player who fed it [C] | `BreedableComponent` (`mLoveTicks`, `mBreedCooldown`, `mLoveCause`); the cooldown to set is read in the definition | same name |
| `CelebrateHuntComponent` | ai | `minecraft:celebrate_hunt` [J] | `CelebrateHuntComponent` (`mSource`, `mTicks`, `mSoundTicks`), present while the mob celebrates | same name |
| `DespawnComponent` | ai | flag: `minecraft:despawn` is active [C] | read in the definition by `MobActor::_shouldDespawn` | not needed: an empty flag of the definition |
| `DwellerComponent` | ai | `minecraft:dweller` [J] | `DwellerComponent` (`mDweller`, a `MobDweller`), kept once the mob had one | same name |
| `EconomyTradeableComponent` | ai | `minecraft:economy_trade_table` [J] | `MobActor::mEconomy` (`MobEconomy`) | replace `MobEconomy` |
| `EntitySensorComponent` | ai | `minecraft:entity_sensor`: the subsensors, copied from the definition, and the tick each looks around again [C] | `EntitySensorComponent` (`mEntityCooldowns`); the subsensors are read in the definition | same name |
| `EnvironmentSensorComponent` | ai | flag: `minecraft:environment_sensor` is active [C] | read in the definition by `EntityEvents::fireSensor`, for mobs and players | not needed: an empty flag of the definition |
| `EquipItemComponent` | ai | `minecraft:equip_item` [J] | `PickupItemsGoal` and equipment code | to create |
| `ExecuteEntityEventRequestComponent` | ai | request: run an entity event in a later pass of the tick [C] | `MobActor::fireEvent`, `EntityEvents` | not needed: the event runs at once |
| `HeartbeatServerComponent` | ai | `minecraft:heartbeat`: the interval the client plays the heartbeat at [C] | `HeartbeatServerComponent` (`mIntervalTicks`), run by `MobAmbientSounds` | same name |
| `HomeComponent` | ai | `minecraft:home`: the position and its dimension, both saved, the ticks before the block of `home_block_list` is looked at; the restriction is copied from the definition [C] | `HomeComponent` (`mPosition`, `mDimension`, `mCheckTicks`); the restriction is in `PathOptions` and the goals | same name |
| `InstantDespawnComponent` | ai | flag: `minecraft:instant_despawn` is active [C] | read in the definition by `MobActor::_tickInstantDespawn` | not needed: an empty flag of the definition |
| `InteractComponent` | ai | `minecraft:interact`: the ticks before the next interaction that has a cooldown, and the interactions of the definition [C] | `InteractComponent` (`mCooldownCounter`); the interactions are read in the definition | same name |
| `IsPanickingFlagComponent` | ai | flag: the mob panics, for the `is_panicking` filter [C] | present while `PanicGoal` runs | same name |
| `LegacyTradeableComponent` | ai | `minecraft:trade_table` [J] | trade code (Trade) | to create |
| `LookedAtComponent` | ai | `minecraft:looked_at`: the definition, the ticks before the next look and the ticks something has looked at the mob [C] | `LookedAtComponent` (`mSource`, `mCooldown`, `mLookTicks`) | same name |
| `NoActionTimeComponent` | ai | the ticks since something hurt the mob or a player came within its despawn distance; a monster in the light counts three a tick [C] | `NoActionTimeComponent` (`mTicks`) | same name |
| `NpcComponent` | ai | `minecraft:npc` [J] | NPC dialogue code | to create |
| `OpenDoorAnnotationComponent` | ai | `minecraft:annotation.open_door`: the doors to swing back, the oldest first [C] | `OpenDoorAnnotationComponent` (`mDoors`), run by `DoorAnnotations` | same name |
| `PersistentComponent` | ai | flag: the actor does not despawn: `minecraft:persistent`, or it was tamed, named, picked something up [C] | present on every actor but those the natural spawner makes; `minecraft:persistent` is read in the definition | same name |
| `RaidBossComponent` | ai | the raid boss bar [N] | raids | to create |
| `RaidTriggerComponent` | ai | `minecraft:raid_trigger` [J] | the active component of `ServerPlayer::getDefinition`, read by `PlayerRaidState` | to create |
| `RemoveInPeacefulFlagComponent` | ai | flag: removed in peaceful [N] | `MobActor::shouldRemoveInPeaceful`, from the class or `minecraft:remove_in_peaceful` | not needed: an empty flag of the definition |
| `SchedulerComponent` | ai | `minecraft:scheduler`: the scheduled event whose filters hold [C] | `SchedulerComponent` (`mSource`, `mScheduledEvent`) | same name |
| `SetHomePositionRequestComponent` | ai | per tick: set the home; removed at the end of the tick [C] | `MobActor::setHomePosition` | not needed: it writes `HomeComponent` at once |
| `ShareableComponent` | ai | `minecraft:shareables` [J] | `MobShareables` (stateless, reads the definition) | to create |
| `SitComponent` | ai | `minecraft:sittable` [J] | `MobTamingStateComponent::mSitting` | split from `MobTamingStateComponent` |
| `SneezeComponent` | ai | the ticks since the panda's sneezing flag went up, 0 without it [C] | `SneezeGoal` | not needed: the goal counts its own ticks |
| `SpawnActorComponent` | ai | `minecraft:spawn_entity`: per entry, the ticks before the next spawn and whether a single use is spent [C] | `SpawnActorComponent` (`MobEntitySpawner`, shared as a spawn can move the mob to another world) | same name |
| `SphericalLookControlComponent` | ai | `minecraft:spherical_look_control` [J], a beta component no vanilla mob has: turns the head along one arc | none: not read from packs | not needed while it is beta |
| `SuspectTrackingComponent` | ai | `minecraft:suspect_tracking`: the block something last disturbed the mob from, and the tick [C] | `SuspectTrackingComponent` (`mPosition`, `mTick`), present while there is a suspect | same name |
| `TameableComponent` | ai | `minecraft:tameable`: the chance and the items, copied from the definition [C] | read in the definition by `MobActor::_tryTame`; the owner is synched actor data | not needed: it holds nothing that changes |
| `TargetNearbyComponent` | ai | `minecraft:target_nearby_sensor`: whether the target was in range, out of range and in sight on the previous tick, and how far it was [C] | `TargetNearbyComponent` (`mInsideRange`, `mOutsideRange`, `mSeen`), present while the mob has a target | same name |
| `TeleportComponent` | ai | `minecraft:teleport`: its settings, copied from the definition, and the ticks before the next random teleport [C] | `TeleportComponent` (`mCountdown`); the settings are read in the definition | same name |
| `TimerComponent` | ai | `minecraft:timer`: the interval, the tick it fires at, whether it fired, whether it loops [C] | `TimerComponent` (`mSource`, `mStamp`, `mExecuted`, `mLoaded`) on mobs and players, run by `DefinitionTimer` | same name |
| `TradeResupplyComponent` | ai | trade resupply [N] | `MobEconomy` | to create |
| `TrailComponent` | ai | `minecraft:trail`: its settings, copied from the definition [C] | the definition, `MobActor::mTrail` (`MobTrail`) for the block the mob was on | not needed: it holds nothing that changes |
| `TransformationComponent` | ai | `minecraft:transformation`: the ticks before the mob turns [C] | `TransformationComponent` (`mSource`, `mTicks`) | same name |
| `VisibilityCacheComponent` | ai | the actors seen and those not seen, both forgotten each tick [C] | `MobActor::mSightCache` | not needed: the mob keeps the last answer of the tick |
| `WitherBossPreAIStepResultComponent` | ai | per tick: wither state before the AI step; removed at the end of the tick [C] | `WitherActor` | not needed: it links two passes, `WitherActor` runs them in one tick |
| `ScaleByAgeComponent` | collision | `minecraft:scale_by_age`: the scales at birth and once grown; the scale in between is worked out when the definition is applied, not as the mob grows [C] | `ScaleByAge` of the active groups, read by `MobActor::_resolveDefinitionSize` | not needed: the compiled definition holds it |
| `SubBBsComponent` | collision | the boxes of an actor made of several, moved with it: the parts of the ender dragon, a taller box over the ravager; the aim of a player and the liquids look at them [C] | `EnderDragon::mParts`; the ravager has its one box | not needed: the dragon keeps its parts |
| `ActorDiedComponent` | combat | per tick: died this tick; removed at the end of the tick [C] | death handling in `ServerNetworkHandlerHealth.cpp` | to create |
| `ActorIsKnockedBackOnDeathFlagComponent` | combat | flag: the hit that took the last health pushed the actor: its body is not immobile and keeps its motion [C] | the same flag, set by `Actor::knockBack`, read by `Actor::isKnockedBackOnDeath` | same name |
| `ApplyKnockbackRulesComponent` | combat | `minecraft:apply_knockback_rules`: the presets, copied from the definition: a filter, the two powers, the cap, the slowdown, aimed or not, scaled by the damage or not [C] | `KnockbackRules::select`, from the definition | not needed: it holds nothing that changes |
| `AreaAttackComponent` | combat | `minecraft:area_attack` [J] | `AreaAttackComponent` (the settings and `mCooldowns` per target), run by `MobAreaAttack` | same name |
| `AttackCooldownComponent` | combat | `minecraft:attack_cooldown` [J] | `MobAttackCooldownComponent` (`mSource`, `mTicksRemaining`) | rename from `MobAttackCooldownComponent` |
| `BossComponent` | combat | `minecraft:boss`: the boss bar [J] | boss bars of `WitherActor` and `EnderDragon`, `ServerPlayer::getBossBars` | to create |
| `BurnsInDaylightComponent` | combat | `minecraft:burns_in_daylight` [J] | `SunlightBurn::tick` | to create |
| `DamageOverTimeComponent` | combat | `minecraft:damage_over_time` [J] | `DamageOverTimeComponent` (`mSource`, `mHurtCountdown`) | same name |
| `DamageSensorComponent` | combat | `minecraft:damage_sensor`: the triggers, copied from the definition, and the last damage, whether it was fatal and its cause, for the filters its triggers test [C] | `MobActor::_damageTrigger`, from the definition; the filters get the damage from `EntityFilter::DamageScope` | not needed: the state lasts as long as the test of a hit |
| `DealKineticDamageComponent` | combat | damage dealt by a charged kinetic weapon [N] | `UseKineticWeaponGoal` | to create |
| `ExperienceRewardComponent` | combat | `minecraft:experience_reward` [J] | `ServerActor::takeDeathExperience` and its overrides | to create |
| `ExplodeComponent` | combat | `minecraft:explode` [J] | `ExplodeComponent` (`mExplode`, a `MobExplode`) | same name |
| `FreezingComponent` | combat | freezing progress [N] | `FreezingSystem` | to create |
| `FreezingImmuneComponent` | combat | cannot freeze [N] | `Actor::canFreeze` | to create |
| `FreezingImmuneFromEquipmentComponent` | combat | cannot freeze thanks to leather armor [N] | `FreezingSystem` | to create |
| `FreezingVulnerableComponent` | combat | can freeze [N] | `Actor::canFreeze` overrides | to create |
| `HurtOnConditionComponent` | combat | `minecraft:hurt_on_condition` [J] | the definition's `HurtOnCondition` field | to create |
| `IllagerBeastBlockedComponent` | combat | `minecraft:ravager_blocked`: the push and the weighted reactions of an attacker a shield blocked, copied from the definition [C] | `MobActor::onAttackBlocked`, from the definition | not needed: it holds nothing that changes |
| `IsOnHotBlockFlagComponent` | combat | flag: on a magma block [N] | `BlockContactSystem` | to create |
| `MobHurtTimeComponent` | combat | the ticks left of the window after a hit, 10 at the hit [C] | `MobHurtTimeComponent::mHurtTime`, `Actor::getNoDamageTicks` | same name |
| `ShooterComponent` | combat | `minecraft:shooter` [J] | `MobShooter` (stateless, reads the definition) | to create |
| `SwellComponent` | combat | creeper swell [N] | creeper fuse (`MobExplode`) | to create |
| `TickDeathNeededComponent` | combat | flag: the death must tick [N] | the dead branch of `tickActors` | to create |
| `MobEffectComponent` | effects | `minecraft:mob_effect`: an effect given to actors near [J] | `MobEffectAuraStateComponent` | rename from `MobEffectAuraStateComponent` |
| `MobEffectImmunityComponent` | effects | `minecraft:mob_effect_immunity` [J] | `Actor::canBeAffected` overrides | to create |
| `TickMobEffectsSystem::RemoveMobEffectsRequestComponent` | effects | request: remove effects [N] | `Actor::removeEffect` callers | to create |
| `TickMobEffectsSystem::UpdateMobEffectAttributesRequestComponent` | effects | request: update the attributes the effects change [N] | `MobEffectManager::consumeAttributesDirty` | to create |
| `EntityArmorEquipmentSlotMappingComponent` | equipment | how armor slots map to equipment slots (body slot) [N] | `MobActor::_isBodySlot` | to create |
| `OnEquipmentChangedComponent` | equipment | `minecraft:on_equipment_changed`: the event when equipment changes [J] | `MobEquipmentChangedComponent::mItems` | rename from `MobEquipmentChangedComponent` |
| `SlotDropChancesComponent` | equipment | equipment drop chances [N] | `MobEquipment` drop chances | to create |
| `NameableComponent` | identity | `minecraft:nameable`: the name actions, whether the name always shows, whether a name tag works; naming a mob makes it persistent [C] | the definition, read by `MobActor::_tryNameTag`, and `ServerActor::mNameTag` | not needed: the definition holds it |
| `ContainerComponent` | inventory | `minecraft:inventory`: the container of the actor; the hopper pass fills it [C] | `ServerActor::getEntityContainer`: `VehicleChest` on minecarts and boats, `MountInventory` on chested mounts | not needed: the class holds it |
| `ArmorStandPoseIndexComponent` | kind | the pose of an armor stand, told as actor data 79 and saved with the last redstone signal, which sets it [C] | `ArmorStandActor::mPoseIndex`, `_tickRedstone` | not needed: only the armor stand reads it |
| `HangingActorFlagComponent` | kind | flag: paintings and leash knots, given by the class they share [C] | `PaintingActor` and `LeashKnotActor` | not needed: the class says it |
| `MonsterFlagComponent` | kind | flag: monster; a pass adds two ticks to `NoActionTimeComponent` each tick a monster stands in a light over one half [C] | `ActorCategory`. Left: those two ticks, which belong with `NoActionTimeComponent` | not needed: the class says it |
| `VillagerV2FlagComponent` | kind | flag: villager, for the pass that keeps a sleeping one from travelling [C] | `VillagerV2Actor::tickMovement` | not needed: the class says it |
| `CommandBlockComponent` | other | `minecraft:command_block`: the command block of a minecart [J] | `MinecartActor::mCommand` | not needed: only the minecart has one |
| `HopperComponent` | other | `minecraft:item_hopper`: the wait before the next item, back to 0 on another block, and its length; its own pass takes from the container above, else picks items up [C] | `MinecartActor::mHopperCooldown`, `_tickHopper`. Left: composters above it, and the component on a mob of a pack | not needed: only the minecart has one |
| `ActorDataControllingSeatIndexComponent` | vehicle | the seat that steers, sent as actor data: 0 for every vehicle of the game [C] | the first passenger steers | not needed: no definition of the game asks for another |
| `ActorDataHorseFlagComponent` | vehicle | the flags of a horse, sent as actor data 16: grazing is the only one read by what it takes part in here [C] | the tamed, saddled, chested and rearing flags of `ActorFlags` | not needed: the flags the viewers draw go out with the others |
| `ActorDataHorseTypeComponent` | vehicle | the kind of horse, sent as actor data 19 for the oldest saves [N] | the identifier and the variants of `MobActor` | not needed: each kind has its own identifier |
| `ActorDataJumpDurationComponent` | vehicle | the ticks the viewers draw a hop over, sent as actor data 10 [C] | present on a rabbit while its viewers draw the hop | same name |
| `ActorDataSeatOffsetComponent` | vehicle | where a passenger sits from the middle of its vehicle, its own height added; sent as actor data 56 [C] | `RideSystem::syncedSeatOf`, sent when it changes | not needed: it is worked out from the seats |
| `ActorLinkQueueComponent` | vehicle | the links between actors that wait for both to be there [N] | `ServerActor::mPendingPassengers`, served by `ServerNetworkHandler` | not needed: a queue between the load and the first tick |
| `AddRiderComponent` | vehicle | `minecraft:addrider` [J] | `MobAddRider`, a queue of the riders still to spawn | not needed: it is empty after the first tick |
| `AddToLeashedEntitiesRequestComponent` | vehicle | request: join the list of a holder [C] | `ActorLeash::attach` | not needed: no list |
| `AdultRidingHeightOffsetComponent` | vehicle | what a grown rider adds to the height of its seat: -0.5 for the undead, the illagers and the piglins [C] | `MobActor::getAdultRidingHeight` | not needed: it never changes for a class |
| `BoatMovementComponent` | vehicle | how a boat moves on: its spin, how long it has been under water, whether it can be steered [N]; 20 bytes, the friction last [C] | `BoatMovementComponent` | same name |
| `CuttableLeashComponent` | vehicle | flag: shears cut its lead, `can_be_cut` [C] | `ActorLeash::cutLeads`, from the definition | not needed: it holds nothing that changes |
| `DashActionComponent` | vehicle | `minecraft:dash_action`: cooldown in ticks, the two momentums, under water, the way of the rider or of the mount [C] | `EntityDefinitions::DashAction`, the definition's field | not needed: it holds nothing that changes |
| `EjectedByActivatorRailFlagComponent` | vehicle | flag beside the request to leave a vehicle: by an activator rail, so the way off is looked for along the rail [C] | `RideSystem::ejectAll` from `MinecartActor::_activate` | left: the passenger is put at its seat, not beside the rail |
| `EquippableComponent` | vehicle | `minecraft:equippable`: the slots and what they take [J] | `EntityDefinitions::Equippable`, the definition's field, and `MountInventory` | not needed: it holds nothing that changes |
| `JumpPendingScaleComponent` | vehicle | the jump or dash a mount still has to give, 0 without one: 0.4 to 1 [C] | `JumpPendingScaleComponent`, there while one waits | same name |
| `JumpRidingScaleComponent` | vehicle | how far the rider has charged it: a tenth a tick for ten ticks, back towards 0.8 after that [C] | `JumpRidingScaleComponent` on the player, with the ticks the game keeps in its input state | same name |
| `LeashableComponent` | vehicle | `minecraft:leashable`: the presets, whether it can be cut or stolen, the spin of the actor and its rope [C] | `ActorLeash`, a member of `MobActor` and `BoatActor` | left: the holder and the spin still in the class; `can_be_stolen` |
| `LeashableToComponent` | vehicle | `minecraft:leashable_to`: what else can be led by it [C] | `ActorLeash::tieHeldLeads`, from the definition | not needed: it holds nothing that changes |
| `LeashedEntitiesComponent` | vehicle | the actors this one holds on a leash, for the leash knot and the shears [C] | the holder of each `ActorLeash` near | not needed: only a click with shears or a lead asks for them |
| `MobOnPlayerJumpRequestComponent` | vehicle | request: the charge of a released jump, from 0 to 100: a mount turns it into 0.4 to 1, a horse rears [C] | `RideControlSystem::_askJump`, at once | not needed: nothing waits for a pass |
| `MountTamingComponent` | vehicle | the temper, the ticks a player has been on it, what a failure adds, 60 ticks between two attempts [C] | `MountTamingComponent`: the temper and the ticks | same name |
| `OutOfControlComponent` | vehicle | `minecraft:out_of_control`: a boat over a bubble column cannot be steered [J] | `BoatMovementComponent::mOutOfControl`, from the water the boat is in | not needed: the boat's class swaps its own groups |
| `PassengerYRotLimitComponent` | vehicle | how far a passenger may turn from where its seat faces: 181 without a limit; the seat says so in actor data 57 to 60 [C] | `RideSystem::appendSeatData` and `syncPassengerPositions`, from the seats of the definition | not needed: nothing keeps it but the seat |
| `PassengersToPositionComponent` | vehicle | a list of the passengers the pass has to place this tick [C] | `RideSystem::syncPassengerPositions`, after each move of a vehicle | not needed: no pass |
| `PositionPassengerRequestComponent` | vehicle | per tick: place the passengers; removed at the end of the tick [C] | `RideSystem::syncPassengerPositions`, after each move of a vehicle | not needed: no pass |
| `PreviousLeashHolderComponent` | vehicle | the holder a client last saw, for the list of its new one [C] | nothing | not needed: the client keeps it for itself |
| `RailActivatorComponent` | vehicle | `minecraft:rail_sensor`: what a powered activator rail does, and whether it was powered last tick [C] | `MinecartActor::_activate`, with the kind of the minecart and `mActivated` | not needed: the class knows the rail sensor of each kind |
| `RailMovementComponent` | vehicle | `minecraft:rail_movement`: the top speed and the slowdown of a minecart [C] | `MinecartActor::_moveAlongRail` | not needed: it holds nothing that changes |
| `RemoveAllPassengersRequestComponent` | vehicle | request: drop every passenger, as when the vehicle has no seat any more [C] | `RideSystem::ejectAll`, at once; `MobActor::_dropSeatlessRiders` | not needed: nothing waits for a pass |
| `RemoveFromLeashedEntitiesRequestComponent` | vehicle | request: leave the list of a holder [C] | `ActorLeash::detach` | not needed: no list |
| `RemovePassengersComponent` | vehicle | per tick: the passengers that leave, for the passes that place them and send the links [C] | `RideSystem::dismount`, at once | not needed: nothing waits for a pass |
| `RideableComponent` | vehicle | `minecraft:rideable`: the seats, their turn, limit and camera, who may ride, the way off [C] | `EntityDefinitions::Rideable`, the definition's field; left: `pull_in_entities` of mobs and `dismount_mode` look_direction | not needed: it holds nothing that changes |
| `RidingHeightComponent` | vehicle | the height of a rider over its seat in place of its own: 0.2 for an endermite [C] | `MobActor::getAdultRidingHeight` | not needed: it never changes for a class |
| `SnapOnRailComponent` | vehicle | per tick: the rail under the minecart, where it is snapped to it and how it leaves it; removed at the end of the tick [C] | locals of `MinecartActor::_moveAlongRail` | not needed: the passes are one function |
| `StopRidingRequestComponent` | vehicle | request: get off, with flags beside it that say why [C] | `RideSystem::dismount`, at once | not needed: nothing waits for a pass |
| `StrengthComponent` | vehicle | `minecraft:strength` [J] | `StrengthComponent`, there once the strength of a llama is known from its save or its parents | same name |
| `UnleashRequestComponent` | vehicle | request: unleash, on the next tick [C] | `ActorLeash::detach`, at once | not needed: nothing waits for a pass |
| `GameEventListenerComponent` | world | the listener of an actor for the game events around it [N] | `ServerActor::getGameEventListener`: the warden and the allay | not needed: the class gives it |
| `VibrationDataComponent` | world | the vibration on its way to an actor and the last one heard [N] | `VibrationListener`, which sensors use too | not needed: the listener holds it |
| `VibrationListenerComponent` | world | `minecraft:vibration_listener` [J] | `WardenActor` and `AllayActor` create theirs; a mob of a pack with the component hears nothing | not needed: the class says it |

Nothing in Falcon yet:

- **ai**
  - `BehaviorComponent`: `minecraft:behavior` trees [N]. Not needed: no vanilla mob has it, not read from packs.
  - `BlockBreakSensorComponent`: `minecraft:block_sensor`: the radius, the sources and the events, copied from the definition, and the listener that hears the blocks break [C]. read in the definition by `BlockSensor`, which every broken block calls. Not needed: it holds nothing that changes.
  - `BribeableComponent`: `minecraft:bribeable`: the ticks a bribed mob refuses another bribe [C]. `BribeableComponent` (`mBribeTicks`), present while they run. Same name.
  - `BucketableComponent`: flag: a bucket catches the mob [C]. `MobBucket` lists the six mobs and their buckets. Not needed: an empty flag, `MobActor::_tryBucket` asks `MobBucket`.
  - `CanJoinRaidComponent`: can join a raid [N]. To create.
  - `CanSeeInvisibleFlagComponent`: flag of the guardians: an invisible target is found from as far as any other [C]. `CanSeeInvisibleFlagComponent`. Same name.
  - `DanceComponent`: the range a parrot (3.46) or an allay (10) hears a jukebox from, and the jukebox it dances to [C]. a constant of the two classes, `MobDance` looks for a playing jukebox. Not needed: the dance itself is an actor flag.
  - `DryingOutTimerComponent`: `minecraft:drying_out_timer`: the times and events, copied from the definition, the ticks left and whether the mob dries, is dry or stopped [C]. `DryingOutTimerComponent` (`mSource`, `mTicks`, `mState`). Same name.
  - `ExecuteEventOnBlockRequestComponent`: per tick: run a block's event; removed at the end of the tick [C]. Not needed: `EntityEvents` runs the block's event at once.
  - `FireEventCaravanChangedRequestComponent`: request: tell the game's telemetry that a caravan grew or shrank [C]. Not needed: Falcon sends no telemetry.
  - `FlockingComponent`: `minecraft:flocking` [J]. To create.
  - `GeneticsComponent`: `minecraft:genetics`: a main and a hidden allele per gene [C]. `GeneticsComponent` (`mGenes`). Same name.
  - `GiveableComponent`: `minecraft:giveable`: per trigger, the tick it takes an item again [C]. `GiveableComponent` (`mNextGives`). Same name.
  - `GroupSizeComponent`: `minecraft:group_size` [J]. To create.
  - `GrowsCropComponent`: `minecraft:grows_crop`: the charges left and the plant grown last [C]. `GrowsCropComponent` (`mCharges`, `mChance`, `mLastCrop`), present while the component is active. Same name; cave vines are not grown yet.
  - `HideComponent`: hiding (villagers at a raid) [N]. To create.
  - `InsideBlockNotifierComponent`: `minecraft:inside_block_notifier`: per block, its events, whether the actor is in it and was on the previous tick [C]. `InsideBlockNotifierComponent` (`mSource`, `mInside`), on mobs. Same name; the boats, the only ones with it in the game's definitions, have their own code for bubble columns.
  - `InsomniaComponent`: `minecraft:insomnia`: the days before phantoms come, copied from the definition, and the ticks since the player slept [C]. `InsomniaComponent` (`mTicks`) on players, `PlayerDefinition` reads the days. Same name.
  - `InteractPreventDefaultFlagComponent`: flag of players, armor stands and falling anvils: a click on one does not go on to use the held item [C]. read by the client before it sends the click. Not needed: client side.
  - `IsChasingDuringPlayFlagComponent`: flag: a child that runs after the friend it picked, until its play ends; no other child picks it [C]. `IsChasingDuringPlayFlagComponent`. Same name.
  - `JoinRaidQueuedFlagComponent`: flag: queued to join a raid [N]. To create.
  - `ManagedWanderingTraderComponent`: flag: the trader the schedule sent [C]. `WanderingTraderSchedule` keeps the unique id of its trader. Not needed: the game only adds it, nothing reads it.
  - `MingleComponent`: villagers mingling [N]. To create.
  - `OfferFlowerTickComponent`: the ticks a golem has held a flower out, present only then: the mob that takes the flower removes it [C]. `OfferFlowerTickComponent` (`mTicks`). Same name.
  - `OnUseItemComponent`: reacts to an item used on it [N]. To create.
  - `PeekComponent`: `minecraft:peek`: its events, whether the shulker had a target, the ticks left of an idle look [C]. `PeekComponent`, without the events, which stay in the definition. Same name.
  - `PersistSitComponent`: flag: the mob goes on sitting once loaded [C]. `continue_sitting_on_reload` is read in the definition by `MobActor::saveNbt` and `loadNbt`. Not needed: an empty flag of the definition.
  - `PreferredPathComponent`: `minecraft:preferred_path`: the costs of the blocks and the jump, copied from the definition [C]. read in the definition into `PathOptions`. Not needed: it holds nothing that changes.
  - `ResetTargetRequestComponent`: per tick: drop the target; removed at the end of the tick [C]. Not needed: `MobActor::clearTarget` drops it at once.
  - `RollCounterComponent`: the ticks since the panda's rolling flag went up, 0 without it [C]. Not needed: `RollGoal` counts its own ticks.
  - `ShulkerPeekAmountComponent`: how far the shell has come on its way, from 0 to 1, 0.05 a tick; the box follows it [C]. `ShulkerPeekAmountComponent`. Same name.
  - `SpawnEggInteractComponent`: flag: an egg of its kind used on it hatches a baby [C]. read in the definition by `MobActor::_trySpawnEggBaby`. Not needed: an empty flag of the definition.
  - `TimeMarkerSensorComponent`: `minecraft:time_marker_sensor`, a beta component no vanilla mob has [C]. Not needed: not read from packs.
  - `TrustComponent`: the players a fox trusts [C]. `TrustComponent` (`mTrustedPlayers`). Same name.
  - `TrustingComponent`: `minecraft:trusting`: the chance and the items, copied from the definition [C]. read in the definition by `MobActor::_tryTrust`; the trust itself is an actor flag. Not needed: it holds nothing that changes.

- **breathing**
  - `PreviousBreathTickComponent`: the last breath tick [N]. To create.

- **combat**
  - `CombatRegenerationComponent`: `minecraft:combat_regeneration` [J]. To create.
  - `DamageNearbyMobsComponent`: damages mobs that touch it [N]. To create.
  - `HealableComponent`: `minecraft:healable` [J]. To create.
  - `HitboxComponent`: hitboxes [N]. To create.
  - `HumanoidMonsterAttackStateComponent`: attack state of humanoid monsters [N]. To create.
  - `IgnoreCannotBeAttackedComponent`: attacks even what cannot be attacked [N]. To create.
  - `SpawnExperienceOrbRequestQueueComponent`: experience orbs to spawn [N]. To create.
  - `SpawnOnDeathComponent`: spawns something on death [N]. To create.

- **equipment**
  - `LegacyActorArmorListenerContainerOwnerComponent`: listens to armor changes [N]. To create.
  - `NeedsUpgradeToBodySlotFlagComponent`: flag: armor saved before the body slot must move to it [N]. To create.
  - `SkipBodySlotUpgradeFlagComponent`: flag: no body slot upgrade [N]. To create.

- **kind**
  - `BatFlagComponent`: flag: bat [N]. In Falcon: the class. Not needed: the class says it.
  - `BeeFlagComponent`: flag: bee [N]. In Falcon: the class. Not needed: the class says it.
  - `BlazeFlagComponent`: flag: blaze; always in full light for the pass that ages monsters [C]. In Falcon: the class. Not needed: the class says it.
  - `BreaksFallingBlocksFlagComponent`: flag: a falling block that touches it breaks: boats, shulkers, armor stands [C]. `BreaksFallingBlocksFlagComponent`, read by `FallingBlock`. Same name.
  - `CamelFlagComponent`: flag: camel [N]. In Falcon: the class. Not needed: the class says it.
  - `ChickenFlagComponent`: flag: chicken [N]. In Falcon: the class. Not needed: the class says it.
  - `DolphinFlagComponent`: flag: dolphin [N]. In Falcon: the class. Not needed: the class says it.
  - `EnderDragonFlagComponent`: flag: ender dragon [N]. In Falcon: the class. Not needed: the class says it.
  - `EnderManFlagComponent`: flag: enderman [N]. In Falcon: the class. Not needed: the class says it.
  - `EyeOfEnderFlagComponent`: flag: eye of ender [N]. In Falcon: the class. Not needed: the class says it.
  - `FallingBlockFlagComponent`: flag: falling block [N]. In Falcon: the class. Not needed: the class says it.
  - `FishFlagComponent`: flag: fish [N]. In Falcon: the class. Not needed: the class says it.
  - `GuardianFlagComponent`: flag: guardian [N]. In Falcon: the class. Not needed: the class says it.
  - `HorseFlagComponent`: flag: horse [N]. In Falcon: the class. Not needed: the class says it.
  - `IllagerBeastFlagComponent`: flag: ravager [N]. In Falcon: the class. Not needed: the class says it.
  - `IsFishableFlagComponent`: flag of every actor but the armor stand and the ender dragon: a fishing hook can catch it [C]. In Falcon: `ServerActor::isFishable`. Not needed: the class says it.
  - `LavaSlimeFlagComponent`: flag: magma cube; always in full light for the pass that ages monsters [C]. In Falcon: the class. Not needed: the class says it.
  - `LeashKnotFlagComponent`: flag: leash knot [N]. In Falcon: the class, for balloons only; a mob tied to a fence goes with the leash components. Not needed: the class says it.
  - `PandaFlagComponent`: flag: panda [N]. In Falcon: the class. Not needed: the class says it.
  - `ParrotFlagComponent`: flag: parrot [N]. In Falcon: the class. Not needed: the class says it.
  - `PolarBearFlagComponent`: flag: polar bear [N]. In Falcon: the class. Not needed: the class says it.
  - `PrimedTntFlagComponent`: flag: primed TNT [N]. In Falcon: the class. Not needed: the class says it.
  - `SheepFlagComponent`: flag: sheep [N]. In Falcon: the class. Not needed: the class says it.
  - `ShulkerBulletFlagComponent`: flag: shulker bullet [N]. In Falcon: the class. Not needed: the class says it.
  - `ShulkerFlagComponent`: flag: shulker [N]. In Falcon: the class. Not needed: the class says it.
  - `SlimeFlagComponent`: flag: slime [N]. In Falcon: the class. Not needed: the class says it.
  - `SquidFlagComponent`: flag: squid [N]. In Falcon: the class. Not needed: the class says it.
  - `ThrownTridentFlagComponent`: flag: a thrown trident, for the pass that brings a loyal one back [C]. `ThrownTridentFlagComponent`. Same name.
  - `TropicalFishFlagComponent`: flag: tropical fish [N]. In Falcon: the class. Not needed: the class says it.
  - `VexFlagComponent`: flag: vex [N]. In Falcon: the class. Not needed: the class says it.
  - `WaterAnimalFlagComponent`: flag: water animal [N]. In Falcon: the class. Not needed: the class says it.
  - `WitchFlagComponent`: flag: witch [N]. In Falcon: the class. Not needed: the class says it.
  - `WitherBossFlagComponent`: flag: wither [N]. In Falcon: the class. Not needed: the class says it.
  - `WitherSkullFlagComponent`: flag: wither skull [N]. In Falcon: the class. Not needed: the class says it.
  - `WolfFlagComponent`: flag: wolf [N]. In Falcon: the class. Not needed: the class says it.

- **travel**
  - `WingFlapDataComponent`: the beat of a chicken's, a parrot's or the dragon's wings, for the drawing [C]. Not needed: the client works it out from the moves it sees.
  - `WingFlapVerticalDragComponent`: flag: falls at 0.6 of its speed in the air: chickens and parrots [C]. Not needed: `PhysicsComponent::mFlapsWings`.

- **vehicle**
  - `BoostableComponent`: the boost of a pig or a strider: running or not, ticks, duration, speed multiplier [C]. Same name, there while it runs.
  - `CanBeHijackedByPassengerComponent`: flag: the goals of its passengers may lead its navigation [C]. Not needed: `hijack_mount_navigation` of the melee attack goals finds the mount by itself.
  - `CanVehicleSprintFlagComponent`: flag: runs 0.1 faster when its rider sprints: camels, from their constructor [C]. Not needed: `MobActor::sprintsUnderRider`.
  - `DashCooldownTimerComponent`: the ticks left before a mount can dash again; a sound at the end [C]. Same name, there while they run.
  - `DashJumpFlagComponent`: per tick: a dash is given; removed at the end of the tick [C]. Not needed: `RideControlSystem::releaseJump` gives it where it finds it out.
  - `DismountModeLookDirectionComponent`: `dismount_mode` look_direction: off a strider, the first free place 0, 22.5 or 45 degrees to a side of where the rider looks [C]. To create: a player places itself, only one the server throws off would see it.
  - `DismountModeOnTopCenterComponent`: `dismount_mode` on_top_center: off on top of the vehicle [C]. Not needed: `EntityDefinitions::Rideable::mDismountOnTop`.
  - `DoesServerAuthOnlyDismountFlagComponent`: flag: the server alone places who gets off [C]. Not needed: the actor flag `DoesServerAuthOnlyDismount`.
  - `ExitFromPassengerFlagComponent`: flag beside the request to leave a vehicle: leave the vehicle itself, not only the seat [C]. Not needed: `RideSystem::dismount` does both.
  - `HijackMountNavigationComponent`: flag on a passenger whose goal leads its mount [C]. Not needed: `hijack_mount_navigation` in the settings of the goal.
  - `HorseLandedOnGroundFlagComponent`: flag: the horse came down on this tick: it stops rearing [C]. Not needed: `RideControlSystem::land`, at once.
  - `HorseStandCounterComponent`: the ticks a horse has been rearing, over at 20 [C]. Same name, there while it rears.
  - `HorseWasOnGroundPreTravelComponent`: per tick: on the ground before the travel; removed at the end of the tick [C]. Not needed: a local of the travel.
  - `KeepRidingEvenIfTooLargeForVehicleFlagComponent`: flag: a passenger that was on when the world loaded stays, however wide [C]. Not needed: Falcon only looks at the width when somebody gets on.
  - `MinecartPreNormalTickBlockPosComponent`: per tick: block position before the normal tick; removed at the end of the tick [C]. Not needed: `_moveAlongRail` keeps the rail it started from.
  - `PassengerOfBlockChangedComponent`: the block sat on changed, for its packet [C]. To create with `PassengerOfBlockComponent`.
  - `PassengerOfBlockComponent`: sitting on a block, which only scripts ask for (`startPassengerOfBlock`): it freezes the movement and limits the turn as a seat does [C]. To create with those script methods.
  - `PassengersChangedFlagComponent`: flag: the links of a vehicle have to be sent [C]. Not needed: `RideSystem` sends them at once.
  - `PendingRemovePassengersComponent`: the passengers to remove once the vehicle has moved [C]. Not needed: `RideSystem::dismount`, at once.
  - `PowerJumpFlagComponent`: per tick: a charged jump is given; removed at the end of the tick [C]. Not needed: `RideControlSystem::releaseJump` gives it where it finds it out.
  - `RidingPrevIDComponent`: the vehicle an actor just left: it neither climbs in again nor is pushed by it before they part [C]. Same name, on mobs, for the boats and minecarts that pull them in.
  - `SwitchingVehiclesFlagComponent`: flag beside the request to leave a vehicle: for another one, so no way off is looked for [C]. Not needed: `RideSystem::mount` places the rider on the new seat.
  - `UnderWaterMountBreathingComponent`: flag, `minecraft:underwater_mount_breathing`: the air of a rider under water is neither spent nor refilled [C]. Not needed: `MovementHandler::tickBreathing` asks the definition of the mount.
  - `WasStopRidingServerInitiatedFlagComponent`: flag: the server, not the rider, ended the ride [C]. Not needed: a parameter of `RideSystem::dismount`.

- **world**
  - `PlaceFeatureRequestComponent`: request: place a feature where the actor stands, from `place_feature` in an entity event; the game reads it only behind an experiment [C]. In Falcon: nothing, and no vanilla mob asks for it. Not needed: a pack without the experiment gets the same.
  - `PostGameEventRequestComponent`: per tick: a game event to post; removed at the end of the tick [C]. In Falcon: `Level::postGameEvent`, at once. Not needed: nothing waits for a pass.
  - `VibrationDamperComponent`: flag: what the actor does makes no vibration, `sculk_touch` aside: `minecraft:vibration_damper`, and a dropped item with the tag of that name, wool and carpets [C]. In Falcon: `VibrationListener` reads the definition and the block of the item. Not needed: both already say it.

### Not on the list

Matches Falcon state:

| Component | Domain | Holds | In Falcon today | Status |
|---|---|---|---|---|
| `ActorComponent` | identity | read in six places only, next to the level tick tracking [C] | Falcon's `ActorComponent` holds the Actor pointer: that is the game's `ActorOwnerComponent` | not needed |
| `BaseGameVersionComponent` | world | the world's base game version [N] | `Level::mBaseGameVersion` | later, level entity |
| `CurrentTickComponent` | world | the level tick [C: read with the level tick tracking] | `ServerNetworkHandler::mCurrentTick` | later, level entity |
| `EventingDispatcherComponent` | world | dispatches gameplay events [N] | `EventBus` | later, level entity |
| `EventingRequestQueueComponent` | world | queued gameplay events [N] | `EventBus` | later, level entity |
| `GlobalPauseComponent` | world | the level is paused [N] | `ServerNetworkHandler::isSimulationPaused` | later, level entity |
| `PoiManagerComponent` | world | points of interest [N] | Level POI manager | later, level entity |
| `TickWorldComponent` | world | world ticking [N] | ticking areas | later, level entity |
| `VillageManagerComponent` | world | villages [N] | Level village manager | later, level entity |

Nothing in Falcon yet:

- **client**
  - `ActorLocalPlayerEntityMovedFlagComponent`: state of the local client player [N]. Not needed.
  - `AgentVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `ArmorStandVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `AttackAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `AudioEmitterComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `CatVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `ChickenVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `ControlledByLocalInstanceComponent`: state of the local client player [N]. Not needed.
  - `DisplayObjectMessageRequestComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `EatAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `EmotePlayedTelemetryDataComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `FishAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `FishVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `GetAttachPositionViewsComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `GhastVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `GoatVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `HorseAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `HorseVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `InterpolateMovementNeededComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `IronGolemVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `LegacyMolangVariableComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `LieDownAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `LlamaVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `LocalMoveVelocityComponent`: what a mob asks of its travel, relative to its yaw: side, up, forward [C]. Same name.
  - `LocalPlayerComponent`: state of the local client player [N]. Not needed.
  - `LocalPlayerJumpRequestComponent`: state of the local client player [N]. Not needed.
  - `LocalPlayerPrePlayerTravelComponent`: state of the local client player [N]. Not needed.
  - `LodestoneCompassComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `MobAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `MobVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `MobWalkAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `MovementInterpolatorComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `OcelotVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `OverlayAlphaComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `PillagerPiglinVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `PlayerBobComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `PredictedMovementComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `ProfanityFilterComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `PufferfishVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `QueuedMovementInterpolationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `RabbitVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `RaiseArmAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `RecalculateControlledByLocalInstanceRequestComponent`: state of the local client player [N]. Not needed.
  - `RelativeShadowOffsetComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `ShulkerVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `SkipRedFlashComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `SquidVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `StandAnimationComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `TintColorComponent`: presentation: animation, interpolation, render or client telemetry [N]. Not needed.
  - `TropicalFishVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `VillagerVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.
  - `WasControlledByLocalInstanceComponent`: state of the local client player [N]. Not needed.
  - `WitchVariableIndexComponent`: a Molang variable slot for the render controllers [N]. Not needed.

- **education**
  - `AgentCommandComponent`: commands of the Code Builder agent [N]. Not needed.
  - `AgentFlagComponent`: flag: Code Builder agent [N]. Not needed.
  - `BalloonComponent`: a balloon tied to the actor (Education) [N]. Not needed.
  - `BalloonableComponent`: can take a balloon (Education) [N]. Not needed.
  - `CodebuilderComponent`: Code Builder [N]. Not needed.

- **item**
  - `AllowOffHandItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `ArmorItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `BundleInteractionItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `CanDestroyInCreativeItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `CompostableItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `CooldownItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `DamageItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `DiggerItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `DisplayNameItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `DurabilityItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `DyeableItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `EnchantableItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `EntityPlacerItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `FireResistantItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `FoodItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `FuelItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `GlintItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `HandEquippedItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `HoverTextColorItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `IconItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `InteractButtonItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `ItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `KineticWeaponItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `LiquidClippedItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `MaxStackSizeItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `PiercingWeaponItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `PlanterItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `ProjectileItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `RarityItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `RecordItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `RepairableItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `ShooterItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `ShouldDespawnItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `StackedByDataItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `StorageItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `StorageWeightLimitItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `StorageWeightModifierItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `SwingDurationItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `TagsItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `ThrowableItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `UseAnimationItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `UseModifiersItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `WeaponItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.
  - `WearableItemComponent`: a component of an item definition, not of an actor [N]. Out of scope.

- **network**
  - `NetEventCallbackComponent`: network event callbacks [N]. Not needed.
  - `SendPacketsComponent`: packets to send [N]. Not needed.
  - `ServerSideForceSendAllPlayersSpatialActorNetworkDataComponent`: forces the spatial data to every player [N]. Not needed.

- **other**
  - `DisplayEntityComponent`: a displayed entity [N]. Not needed.
  - `ExternalDataComponent`: external data attached to the actor [N]. Not needed.
  - `OverflowTickComponent`: tick overflow bookkeeping [N]. Not needed.
  - `PickComponent`: pick behaviour [N]. Not needed.
  - `ShouldBeSimulatedComponent`: simulation filter [N]. Not needed.
  - `TransientComponent`: not saved [N]. Not needed.
  - `VariableTickRateComponent`: variable tick rate [N]. Not needed.

- **world**
  - `DimensionStateComponent`: state of a dimension entity [N]. Later, dimension entity.
  - `FiredWorldClockTimeMarkersComponent`: time markers already fired [N]. Later, level entity.
  - `LevelComponent`: the level [N]. Later, level entity.
  - `LoadedChunksComponent`: the loaded chunks [N]. Later, level entity.
  - `RandomComponent`: a random source [N]. Later, level entity.
  - `RandomReferenceComponent`: a shared random source [N]. Later, level entity.
  - `SaveSurroundingChunksComponent`: chunks saved around [N]. Later, level entity.
  - `VanillaSystems::ActorAdapterComponent`: the game's adapter to its actor object [N]. Not needed.
  - `VanillaSystems::BlockSourceFactoryAdapterComponent`: the game's adapter to block access [N]. Not needed.
  - `VanillaSystems::VanillaSystemsEventingComponent`: the game's event adapter [N]. Not needed.

