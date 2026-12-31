# Moving actors to an ECS

Falcon's actors are moving from class members to EnTT components aligned on the game's own components (Bedrock
Dedicated Server 26.70). This guide is for whoever does a step of that migration. The map of the game's components,
the order of the base work and the game's system order are in [components.md](components.md).

Measure every step against `dev` with the benchmark at the end of this page.

## The rule

- **A component exists only if the game has a component of that name, and it takes the game's exact type name**,
  namespace and template arguments included: `StateVectorComponent`, `TagsComponent<IDType<LevelTagSetIDType>>`,
  `TickMobEffectsSystem::RemoveMobEffectsRequestComponent`. Look the name up in [components.md](components.md) before
  writing one. No CI check enforces this: reviewers do.
- State the game keeps somewhere else (in the actor object, in synched actor data, in a level-wide object) stays in
  Falcon's classes. Falcon-only state (plugin hooks, network bookkeeping) stays out of components too.
- Component type names may appear in code, comments and docs. Names of game functions, game systems and addresses may
  not: describe what the game does in plain words, as [AGENTS.md](../../AGENTS.md) says.
- Scope: the server simulation components. The script API's reflection types and the Editor's types are out.

## What is there today

- **One `entt::registry` per `World`**, shared by its levels (a Falcon `Level` is one dimension of a `World`), with a
  `std::shared_ptr<ActorRegistryLifetime>` in its context so queued work can tell the registry is gone
  (`Level::createActorRegistry`, `Level::getActorRegistry()`). Every actor entity has a `DimensionTypeComponent`; code
  that asks whether two actors share a dimension compares it (`Actor::sharesLevelWith`), not the registries. A
  standalone `Level`, as the tests build, owns its own registry.
- **Every actor has its entity from its construction.** The `Actor` constructor creates it in the registry of the
  actors outside any world (just created, loading, prototypes) and emplaces the base components; `ServerActor`,
  `MobActor` and `ServerPlayer` emplace theirs in their constructors and keep pointers to the ones
  they read often. `getLevelEntity()` stays null until the actor enters a world. A dimension change inside a world
  replaces `DimensionTypeComponent` and drops the per-tick requests; entering a world, changing world or leaving every
  world (`setDimension`, a world closing) copies the components to a new entity of the other registry
  (`_copyComponentsTo`), then the classes take their pointers again (`_bindComponents`).
- **Values.** `Actor`'s state components hold values; none shares a backing any more. `StateVectorComponent` holds the
  position and the motion; `getPosition`, `getMotion` and their setters read it through a cached pointer, so a reference
  to them is good until the actor's next world change. The rotation is in `ActorRotationComponent` (pitch and yaw),
  `ActorHeadRotationComponent` and, on mobs, `MobBodyRotationComponent`; `getRotation` builds the vector from them and
  returns a copy. `ActorDataFlagComponent` holds the actor data flags: the reference `getFlags` returns is good until
  the next world change too, and so is the one `getAttributes` returns (`AttributesComponent`). The active effects are
  in `MobEffectsComponent`; `getEffects` returns the actor's `MobEffectManager`, a member that runs them, keeps the
  event callback and Falcon's derived state, and looks the component up again after every hook or event it runs. The
  combat state is in `OnFireComponent` (present while burning), `IsDeadFlagComponent`,
  `WasHandledBySculkCatalystFlagComponent` and `MobHurtTimeComponent`; the parts with no game component (spawn
  invulnerability, last damage, the knockback override, the freezing block tick) are `Actor` members. On
  server actors, `ActorLimitedLifetimeComponent` is present while a limited life runs and `DeathTickingComponent` from
  the first tick dead; the age (`getLifetimeTicks`) is a `ServerActor` member. The tags are in
  `TagsComponent<IDType<LevelTagSetIDType>>`, as strings until a level tag set exists (`IDType` and `LevelTagSetIDType`
  are only declared, to spell the game's name). `PassengerComponent` (the vehicle ridden) is present while the actor
  rides, `VehicleComponent` (the passengers) while it carries some. `PortalCooldownDurationComponent` holds the portal
  timers; the portal search and the last contact tick are `Actor` members, with no game component.
- **Kinds are empty tag components** (`ActorKindComponents.h`: `PlayerComponent`, `MobFlagComponent`,
  `ProjectileFlagComponent`, ...), emplaced by each class's constructor (`_addKind`) and read with `Actor::hasKind`.
  Kinds the game has no tag for (an arrow, a thrown projectile) are asked of the class.
- **Identity is in components**: `RuntimeIDComponent`, `ActorUniqueIDComponent` and, on server actors,
  `ActorDefinitionIdentifierComponent` (the identifier and the mob's spawn event). `getRuntimeId`, `getUniqueId`,
  `getIdentifier`, `getTypeId` and `getSpawnEvent` read them through cached pointers.
- **A player's state** that the game keeps in components is in the same ones: the game mode, the flight, the item in
  use, the cooldowns, the sleep, the fog stack, the unlocked recipes, the warden warnings and the ids of the account.
  Session, inventory and interface state are `ServerPlayer` members.
- **`ActorOwnerComponent` links the entity to its actor** (`Actor *mActor`), as the game's does; the shooter or owner
  of a projectile is `ServerActor::getOwnerUniqueId`, a member, as the game keeps it in synched actor data.
- **Few systems use views.** `ServerNetworkHandler::_applyPostMoveMobAi` walks a view of
  `PostMoveMobAiRequestComponent, ActorOwnerComponent, MobFlagComponent, MoveControlComponent` and re-checks
  `view.contains(entity)` before each step; `ActorPushSystem` reads `storage<MobFlagComponent>()`; `Level` walks
  `view<ActorOwnerComponent, DimensionTypeComponent>()` to detach actors. Everything else is the per-actor loop of
  `ServerNetworkHandler::tickActors` and `_tickPlayer`, calling methods.
- **A second, private registry** runs the player movement simulation: `PlayerMovementRegistry` keeps
  `SimulatedStateVector`, `MoveInputComponent`, `PlayerTravelComponent` and others in `std::unordered_map` pools. They
  are not EnTT components; `SimulatedStateVector` is the simulation's own state, not the actor's
  `StateVectorComponent`.

## Where it is going

The base work ("socle", [components.md](components.md#the-socle)) changes the layout once; the domain work then moves
state into it.

1. **One registry per world.** The game keeps one registry for all dimensions and puts a `DimensionTypeComponent` on
   every actor: its own views filter on it. A dimension change then replaces one component instead of copying every
   component to another registry.
2. **Components hold values.** No `std::shared_ptr` facade: the accessors read `entity.get<T>()`. A reference held
   across a call that can destroy the entity (scripts, plugins, events) must be re-read after it.
3. **Entity setup in one place.** The base components are emplaced where the entity is created; a class adds its own
   in its constructor; a component that comes from the entity definition (most
   `minecraft:*` JSON components have a game component: `minecraft:breathable` is `BreathableComponent`,
   `minecraft:timer` is `TimerComponent`) is emplaced and removed when the component groups change, as
   `MobActor::_tickDamageOverTime` already does with `get_or_emplace` and `remove`.

## Defining a component

- One header per component in `Falcon.Server/include/World/Actor/Component/`, named after the type
  (`StateVectorComponent.h`). Empty flags can share a header, as `ActorKindComponents.h` does.
- A plain `struct` with the game's name, `m`-prefixed members with default initializers, no behaviour. Keep the
  game's fields where they are known ([components.md](components.md) says what each holds and how sure that is). A
  field Falcon needs and the game does not have gets a one-line comment saying why.
- Flags (`...FlagComponent`) are empty structs: EnTT stores no instance for them, `all_of<T>()` is the test.
  `ActorDataFlagComponent` is not one: it holds the actor data flag words.
- Requests (`...RequestComponent`) are added by whoever asks and removed by the system that serves them, or at the end
  of the tick as the game does for most of them (listed in [components.md](components.md#per-tick-components)).
- `static constexpr bool in_place_delete = true;` when code keeps a pointer to the component while other entities of
  the same storage can be destroyed (today: `AABBShapeComponent`, `AbilitiesComponent`, `ActorDataBoundingBoxComponent`,
  `ActorDataDirtyFlagsComponent`, `ActorDataFlagComponent`, `ActorDefinitionIdentifierComponent`,
  `ActorEquipmentComponent`, `ActorGameTypeComponent`, `ActorHeadRotationComponent`, `ActorItemCooldownsComponent`,
  `ActorRotationComponent`, `ActorUniqueIDComponent`, `AdmireItemComponent`, `AgeableComponent`, `AngerLevelComponent`,
  `AttributesComponent`,
  `BoatMovementComponent`, `BoatPaddleComponent`, `BodyControlComponent`, `BreathableComponent`, `BreedableComponent`,
  `ClientInputLockComponent`, `DimensionTypeComponent`, `DwellerComponent`, `DynamicPropertiesComponent`,
  `ExhaustionComponent`, `ExplodeComponent`,
  `FallDistanceComponent`, `FogCommandComponent`, `HomeComponent`, `InsomniaComponent`, `InteractComponent`,
  `ItemInUseComponent`,
  `JumpControlComponent`, `LocalMoveVelocityComponent`, `LookControlComponent`, `MobBodyRotationComponent`,
  `MobEffectsComponent`, `MobHurtTimeComponent`, `MobJumpComponent`, `MountTamingComponent`, `MoveControlComponent`,
  `MovementSpeedComponent`, `NavigationComponent`, `NoActionTimeComponent`, `OffsetsComponent`,
  `PortalCooldownDurationComponent`,
  `ProjectileComponent`, `PropertyComponent`, `RuntimeIDComponent`, `SitComponent`, `SleepCounterComponent`,
  `SneakingComponent`, `StateVectorComponent`, `SwimAmountComponent`,
  `TagsComponent<IDType<LevelTagSetIDType>>`, `UnlockedRecipesServerComponent`,
  `UserEntityIdentifierComponent`, `WardenSpawnTrackerComponent`, which the classes reach through a cached pointer).
- A plugin can give one actor an entity definition component of its own, or hide one (`DefinitionState::mOwnComponents`).
  `getComponent` answers with it, so read a definition component through the actor, never from the compiled definition.
- A component may point at shared read-only data, such as the `const EntityDefinitions::Component *mSource` of
  `DamageOverTimeComponent`; it never owns a network or session object.

## Writing a system

- A system is a function in `Falcon.Server/src/World/Actor/` that walks a view, near the code it replaces:

  ```cpp
  auto view = registry.view<StateVectorComponent, const AABBShapeComponent>(entt::exclude<IsDeadFlagComponent>);
  for (auto [entity, state, shape]: view.each()) {
      // ...
  }
  ```

- Order: the game's ([components.md](components.md#the-games-system-order)). Wire each new pass into
  `ServerNetworkHandler::tickActors` or `_tickPlayer` where the per-actor code it replaces ran, then delete that code.
- A pass that can run a callback (script event, plugin event, damage, death, spawning, teleport) must not hold a view
  iterator across it: collect the entities first, then check the entity is still valid and still has the components
  before each one, as `_applyPostMoveMobAi` does.
- Read-only passes use `std::as_const(registry).view<const T>()`. No allocation per entity on the tick, and filter with
  the view (`entt::exclude`, a flag) rather than with `try_get` on every entity.
- Main thread only, like the rest of the game state.

## Moving a field into a component

1. Find the game component in [components.md](components.md) and check its status and phase.
2. Create the component, move the member into it, and keep the **public accessor with the same signature**; only its
   body changes. The script bindings (`Falcon.Server/src/Scripting/Binding/`), the plugin API
   (`Falcon.Server/src/Falcon/Plugin/PluginApi*.cpp`) and internal plugins built against the server headers call
   those accessors and must not notice.
3. **Saves**: `ServerActor::saveNbt`/`loadNbt`, `MobActor::saveNbt`/`loadNbt` and `ServerPlayer::saveNbt`/`loadNbt`
   keep their tag names and formats and go through the accessors. Loading runs before the actor enters a world, on
   its entity in the registry of the actors outside any world.
4. **Network**: `ServerNetworkHandler::_sendEntityData`, `syncActorFlags`, `_sendAttributes` and `broadcastActorMove`
   read the accessors; nothing changes for them. What a change has to send leaves at the end of the tick
   (`ServerNetworkHandler::_sendActorChanges`): a setter marks its actor data item (`ServerActor::markDataDirty`), and
   the class that holds it writes the item in `_appendDirtyData`. The flags and the attributes mark themselves.
5. **World changes**: copy the component in the class's `_copyComponentsTo`, take a cached pointer again in
   `_bindComponents`, and extend `tests/ActorLevelRegistryTests.cpp`.
6. Delete the old member and the replaced Falcon component. No compatibility alias.
7. Run the benchmark before and after, and put both results in the pull request.

## What stays out of components

- **Behaviour**: actor classes registered with `FALCON_REGISTER_ACTOR` keep their virtual methods and `matches()`.
  Systems ask components for data and call virtual methods for behaviour; they never compare identifiers.
- **State with no game component**: the player inventory and its container managers, the fishing hook's state, the
  entity definition state (component groups, active definitions), the identifier of a projectile's or a tamed mob's
  owner (the game sends it as synched actor data). The full list is in
  [components.md](components.md#falcon-state-with-no-game-component).
- **Falcon-only state**: the plugin knockback override (`setKnockbackOverride`), plugin-drawn actors
  (`isDrawnByPlugin`), `Actor::exists` liveness, the profiler, and everything about sessions and packets: login
  state, chunk sending, sent-value caches, pending acknowledgements.
- **Level-wide state**: villages and points of interest have components on the game's level entity
  (`VillageManagerComponent`, `PoiManagerComponent`); they move only when a pass needs them, after the actors.

## Benchmark

`FalconActorTickBench` is built with the tests and is not a ctest test:

```sh
cmake -B build -DFALCON_BUILD_EMBEDDED_TESTS=ON
cmake --build build --target FalconActorTickBench
build/Falcon.Server/FalconActorTickBench all
```

- `mobs`: 500 mobs of ten kinds on a stone floor of loaded chunks; times `tickActors` alone.
- `players`: 50 simulated players walking squares, a third of them sprinting; times their input and movement, then the
  actor pass.
- Options: `--ticks n` (600), `--warmup n` (100), `--mobs n`, `--players n`. It prints the mean and the 95th percentile
  in milliseconds per tick, and how many actors are left, which must not change between two builds compared.
