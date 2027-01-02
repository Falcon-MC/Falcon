package surface;

import falcon.api.ArmorSlot;
import falcon.api.BlockFilter;
import falcon.api.BlockPos;
import falcon.api.CameraEase;
import falcon.api.CameraShake;
import falcon.api.ChatStyle;
import falcon.api.CloneMode;
import falcon.api.Container;
import falcon.api.ContainerOpenResult;
import falcon.api.Difficulty;
import falcon.api.Dimension;
import falcon.api.DisplaySlot;
import falcon.api.EffectType;
import falcon.api.Entity;
import falcon.api.EntityQuery;
import falcon.api.EntityState;
import falcon.api.EquipmentSlot;
import falcon.api.GameMode;
import falcon.api.HudElement;
import falcon.api.ImageFit;
import falcon.api.ImageMapGrid;
import falcon.api.ImageMaps;
import falcon.api.InputButton;
import falcon.api.InputPermission;
import falcon.api.Item;
import falcon.api.ItemBlockList;
import falcon.api.ItemLock;
import falcon.api.Level;
import falcon.api.Mirror;
import falcon.api.PermissionDefault;
import falcon.api.Player;
import falcon.api.PlayerInventory;
import falcon.api.ResourcePack;
import falcon.api.Scoreboard;
import falcon.api.Server;
import falcon.api.SignSide;
import falcon.api.SkinImage;
import falcon.api.TextKind;
import falcon.api.Translatable;
import falcon.api.Vec3;
import falcon.api.WallFacing;
import falcon.api.command.CommandParamType;
import falcon.api.command.CommandParameter;
import falcon.api.command.CommandPermission;
import falcon.api.config.ConfigException;
import falcon.api.config.ConfigFile;
import falcon.api.config.ConfigKey;
import falcon.api.content.CustomBlock;
import falcon.api.content.CustomEntity;
import falcon.api.content.CustomItem;
import falcon.api.event.PlayerFoodChangeEvent;
import falcon.api.event.PlayerResourcePackOfferEvent;
import falcon.api.middleware.Middleware;
import falcon.api.middleware.MiddlewareRefusal;
import falcon.api.world.WorldGenerator;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.Optional;
import java.util.OptionalInt;
import java.util.concurrent.CompletableFuture;

/** One check for each function: what it gives, and what it did as the other functions see it. */
final class Checks {
    private static final int QUARTER_TURN = 1;
    private static final float HALF = 0.5f;

    private final SurfacePlugin mPlugin;
    private final List<String> mCalls = new ArrayList<>();
    private CompletableFuture<Object> mWaiting = new CompletableFuture<>();
    private long mFood;

    Checks(SurfacePlugin plugin) {
        mPlugin = plugin;
    }

    void run(String name) throws Exception {
        switch (name) {
            case "workers" -> workers();
            case "workers-done" -> is("the jobs", mCalls, List.of("work", "done"));
            case "server" -> server();
            case "players" -> players();
            case "inventory" -> inventory();
            case "screens" -> screens();
            case "entities" -> entities();
            case "levels" -> levels();
            case "worlds" -> worlds();
            case "items" -> items();
            case "scoreboard" -> scoreboard();
            case "messages" -> messages();
            case "callbacks" -> callbacks();
            case "ticked" -> is("the tasks", mCalls, List.of("task"));
            case "content" -> content();
            case "content-used" ->
                is("the callbacks", mCalls,
                        List.of("use", "use on block 4 99 2 1", "interact 4 100 2 1", "break 4 100 2",
                                "tick surfacejava:ghost", "touch Tester"));
            case "maps" -> maps();
            case "middlewares" -> middlewares();
            case "release" -> mWaiting.complete(null);
            case "refuse" -> mWaiting.completeExceptionally(new MiddlewareRefusal("enough"));
            case "offer" -> offer();
            case "shutdown" -> mPlugin.server().shutdown();
            default -> throw new IllegalArgumentException(name);
        }
    }

    private void is(String what, Object actual, Object expected) {
        mPlugin.is(what, actual, expected);
    }

    private void check(String what, boolean right) {
        mPlugin.check(what, right);
    }

    private Player tester() {
        return mPlugin.server().findPlayer("Tester").orElseThrow();
    }

    private static Item item(String identifier, int count) {
        return Item.create(identifier, count).orElseThrow();
    }

    private void workers() {
        check("the job", mPlugin.scheduler().async(() -> mCalls.add("work"), () -> mCalls.add("done")) != 0);
        WorldGenerator islands = new WorldGenerator("surfacejava:islands");
        int stone = islands.block("minecraft:stone");
        int desert = islands.biome("minecraft:desert");
        islands.onGenerate(chunk -> {
            for (int x = chunk.minX(); x < chunk.minX() + 16; x++) {
                for (int z = chunk.minZ(); z < chunk.minZ() + 16; z++) {
                    chunk.setBlock(x, 64, z, stone);
                    chunk.setBiome(x, z, desert);
                }
            }
        });
        Server server = mPlugin.server();
        check("the generator", server.registerGenerator(islands) && !server.registerGenerator(islands));
        check("its world", server.createWorld("Islands", "surfacejava:islands", "7"));
        Level level = server.level("Islands", Dimension.OVERWORLD).orElseThrow();
        check("its chunk", level.loadChunk(2, 2));
        is("its block", level.blockName(new BlockPos(40, 64, 40)), "minecraft:stone");
        is("its biome", level.biome(new BlockPos(40, 64, 40)), "minecraft:desert");
    }

    private record Settings(GameMode mode, @ConfigKey(value = "limits.players", min = 1) int players,
                            @ConfigKey(optional = true) Map<Integer, String> rewards) {
    }

    private void configuration() throws Exception {
        Path folder = mPlugin.dataFolder().resolve("surface");
        Files.createDirectories(folder);
        // left by the run before
        Files.deleteIfExists(folder.resolve("wrong.yml"));
        for (String extension : List.of("yml", "json", "toml")) {
            String name = "surface/settings." + extension;
            Files.deleteIfExists(mPlugin.dataFolder().resolve(name));
            ConfigFile<Settings> file = mPlugin.openConfig(name, Settings.class);
            Settings settings = new Settings(GameMode.CREATIVE, 5, Map.of(10, "a: b"));
            file.set(settings);
            file.save();
            is("the " + extension + " file", mPlugin.openConfig(name, Settings.class).value(), settings);
        }
        is("the files", mPlugin.configNames("surface"),
                List.of("surface/settings.json", "surface/settings.toml", "surface/settings.yml"));
        Files.writeString(folder.resolve("wrong.yml"), "mode: creative\nlimits:\n  players: 0\n");
        try {
            mPlugin.openConfig("surface/wrong.yml", Settings.class);
            check("a wrong file was read", false);
        } catch (ConfigException exception) {
            check("the error of a wrong file", exception.getMessage().startsWith("surface/wrong.yml:3: limits.players: "));
        }
    }

    private void server() throws Exception {
        configuration();
        Server server = mPlugin.server();
        is("the plugin", mPlugin.name(), "SurfaceJava");
        check("the folder", mPlugin.dataFolder().toString().contains("SurfaceJava"));
        check("the version", !server.version().isEmpty());
        mPlugin.logger().info("a line of the Java plugin");
        is("the players", server.onlinePlayers().size(), 1);
        check("nobody", server.findPlayer("Nobody").isEmpty() && server.entity(99).isEmpty());
        is("the player", server.entity(7001).orElseThrow().type(), "minecraft:player");
        server.broadcast("to everyone");
        check("the difficulty", server.setDifficulty(Difficulty.HARD) && server.difficulty() == Difficulty.HARD);
        check("the block ids",
                server.blockNetworkId("stone", "") != 0 && server.blockNetworkId("nothing", "") == 0
                        && server.blockNetworkId("oak_log", "{\"pillar_axis\":\"x\"}")
                                != server.blockNetworkId("oak_log", ""));
        is("the pickaxe", server.itemInfo("iron_pickaxe").orElseThrow().maxDurability(), 250);
        is("the apple", server.itemInfo("apple").orElseThrow().nutrition(), 4);
        is("the boots", server.itemInfo("diamond_boots").orElseThrow().armorPoints(), 3);
        is("the stone", server.blockInfo("stone").orElseThrow().hardness(), 1.5f);
        check("the stone",
                server.blockInfo("stone").orElseThrow().solid()
                        && !server.blockInfo("stone").orElseThrow().transparent());
        check("the unknown", server.itemInfo("nothing").isEmpty() && server.blockInfo("nothing").isEmpty());

        check("the ban", server.ban("Griefer", "why") && server.isBanned("Griefer"));
        is("the banned", server.bannedNames(), List.of("griefer"));
        check("the pardon", server.pardon("Griefer") && !server.pardon("Griefer"));
        check("the mute",
                server.mute("Loud", 60, "noise") && server.isMuted("Loud") && server.mutedNames().size() == 1
                        && server.unmute("Loud"));
        check("the address",
                server.banIp("203.0.113.9", "why") && server.isIpBanned("203.0.113.9")
                        && server.bannedIps().equals(List.of("203.0.113.9")) && server.pardonIp("203.0.113.9"));
        check("the allow list", server.allowListAdd("Friend") && server.allowList().equals(List.of("Friend")));
        server.setAllowListEnabled(true);
        check("the allow list on", server.allowListEnabled());
        server.setAllowListEnabled(false);
        check("the friend", server.allowListRemove("Friend"));
        server.setMotd("Surface");
        is("the motd", server.motd(), "Surface");
        check("the limit", server.setMaxPlayers(33) && server.maxPlayers() == 33);
        check("the ticks", server.tps() > 0 && server.millisecondsPerTick() >= 0);
        is("the plugins", server.plugins(), List.of("SurfaceJava"));
        is("the plugin's version", server.pluginVersion("SurfaceJava"), Optional.of("3.2.1"));
        check("the plugin is on", server.isPluginEnabled("SurfaceJava"));
        check("the recipes",
                server.recipes().addShaped(
                        "surfacejava:cross", 2, 1, List.of("minecraft:stick", ""), "minecraft:diamond", 2)
                        && server.recipes().remove("surfacejava:cross"));
    }

    private void players() {
        Player player = tester();
        Level world = mPlugin.world();
        check("valid", player.valid());
        player.setOperator(true);
        check("the operator", player.isOperator());
        player.setOperator(false);
        player.setGameMode(GameMode.CREATIVE);
        is("the mode", player.gameMode(), GameMode.CREATIVE);
        player.setGameMode(GameMode.SURVIVAL);
        is("the entity", player.entity().asPlayer().orElseThrow(), player);
        check("the login",
                player.xuid() != null && player.uuid() != null && player.address() != null && player.language() != null
                        && player.protocolVersion() >= 0 && player.deviceOs() < 100);
        check("the ids", player.uniqueId() != 0 && player.entity().runtimeId() == 7001);
        check("the ping", player.ping() >= -1);
        check("the view", player.viewDistance() >= 0 && player.hasChunk(0, 0) && !player.hasChunk(90, 0));
        check("the tag", player.setNameTag("Queen") && player.entity().nameTag().equals("Queen"));
        player.setFood(11);
        is("the food", player.food(), 11f);
        check("the hunger", player.saturation() >= 0 && player.exhaustion() >= 0);
        player.setXpLevel(0);
        is("the points", player.addXp(10), 10);
        is("the level", player.xpLevel(), 1);
        is("the points left", player.xpAtLevel(), 3);
        check("the points", player.totalXp() == 10 && player.xpForNextLevel() > 0);
        is("the levels", player.addLevels(4), 5);
        player.setAllowFlight(true);
        player.setFlying(true);
        check("the flight", player.allowFlight() && player.isFlying() && player.setFlySpeed(0.125f));
        is("the speed", player.flySpeed(), 0.125f);
        check("the scale", player.setScale(HALF) && player.scale() == HALF);
        check("the spawn", player.setSpawnPoint(world, new BlockPos(3, 90, -4)));
        is("the spawn", player.spawnPoint().orElseThrow().position(), new BlockPos(3, 90, -4));
        player.clearSpawnPoint();
        check("no spawn", player.spawnPoint().isEmpty());
        byte[] pixels = new byte[64 * 64 * 4];
        Arrays.fill(pixels, (byte) 0x7f);
        check("the skin",
                player.setSkin("java.skin", new SkinImage(64, 64, pixels)) && player.skinId().equals("java.skin"));
        check("the pixels", Arrays.equals(player.skinImage().rgba(), pixels) && player.skinImage().width() == 64);
        try (Item pearl = item("ender_pearl", 1)) {
            check("the cooldown", player.startItemCooldown(pearl, 20) && player.itemCooldown(pearl) == 20);
        }

        Player bot = mPlugin.server()
                             .spawnSimulatedPlayer("Bot", world, new Vec3(4.5, 100, 4.5), 90, GameMode.CREATIVE)
                             .orElseThrow();
        check("the bot", bot.isSimulated() && !player.isSimulated() && bot.gameMode() == GameMode.CREATIVE);
        player.spawnTo(bot);
        check("shown", player.isSpawnedTo(bot));
        player.despawnFrom(bot);
        check("gone", !player.isSpawnedTo(bot));
        player.spawnTo(bot);
        player.setVisibleTo(bot, false);
        check("hidden", !player.isSpawnedTo(bot));
        check("the bot leaves", bot.removeSimulated() && !player.removeSimulated());

        check("the style",
                player.setChatStyle(ChatStyle.NAME_PREFIX, "[J] ")
                        && player.chatStyle(ChatStyle.NAME_PREFIX).equals("[J] "));
        check("the line", player.chat("hello"));
        check("the command", !player.executeCommand("nosuchcommand"));
        check("the node",
                mPlugin.permissions().add("surfacejava.node", PermissionDefault.FALSE)
                        && !player.hasPermission("surfacejava.node"));
        player.setPermission("surfacejava.node");
        check("the permission",
                player.hasPermission("surfacejava.node") && player.permissionOverride("surfacejava.node") == 1);
        player.unsetPermission("surfacejava.node");
        is("the override", player.permissionOverride("surfacejava.node"), 0);
        check("the locks",
                player.setInputPermission(InputPermission.JUMP, false) && !player.inputPermission(InputPermission.JUMP)
                        && player.inputPermission(InputPermission.CAMERA));
        check("the input",
                player.inputMode() != null && !player.buttonPressed(InputButton.JUMP)
                        && player.movementVector().length == 2);
        check("the transfer", player.transfer("example.org", 19133) && !player.transfer("", 1));
        player.kick("enough");
    }

    private void inventory() {
        Player player = tester();
        PlayerInventory inventory = player.inventory();
        is("the size", inventory.size(), 36);
        inventory.setItem(7, item("stone", 5));
        is("the stone", inventory.item(7).orElseThrow().count(), 5);
        inventory.setSelectedSlot(7);
        check("the slot",
                inventory.selectedSlot() == 7
                        && inventory.heldItem().orElseThrow().identifier().equals("minecraft:stone"));
        check("given", inventory.give(item("stone", 2)) && inventory.item(7).orElseThrow().count() == 7);
        inventory.setArmor(ArmorSlot.HEAD, item("iron_helmet", 1));
        is("the helmet", inventory.armor(ArmorSlot.HEAD).orElseThrow().identifier(), "minecraft:iron_helmet");
        inventory.setOffhand(item("shield", 1));
        is("the shield", inventory.offhand().orElseThrow().identifier(), "minecraft:shield");
        check("the ender chest",
                inventory.enderChestSize() == 27 && inventory.setEnderChestItem(26, item("dirt", 4))
                        && inventory.enderChestItem(26).orElseThrow().count() == 4
                        && inventory.clearEnderChestItem(26));
        inventory.clear();
        check("cleared", inventory.item(7).map(Item::isEmpty).orElse(true));

        int window = player.openWindow(0, new BlockPos(2, 102, 2), 0, 27, (who, id) -> mCalls.add("closed"));
        check("the window", window != 0 && player.setWindowItem(window, 26, item("diamond", 5)));
        is("the diamonds", player.windowItem(window, 26).orElseThrow().count(), 5);
        player.closeWindow(window);
        is("the close", mCalls, List.of("closed"));
        Container container = mPlugin.server().createContainer(54).orElseThrow();
        check("the container",
                container.size() == 54 && container.setItem(53, item("diamond", 5))
                        && container.item(53).orElseThrow().count() == 5 && Container.supportedBy(player));
        ContainerOpenResult opened = container.open(player, "Menu", (who, reason) -> mCalls.add("left"));
        check("the screen: " + opened, opened != null);
        container.close(player);
        container.openWindow(player, 0, new BlockPos(2, 102, 2), 0, (who, id) -> mCalls.add("again"));
        container.close();
        is("the container gone", container.size(), 0);
    }

    private void screens() {
        Player player = tester();
        Entity pig = mPlugin.world().spawnEntity("pig", new Vec3(6.5, 100, 7.5)).orElseThrow();
        player.sendMessage("private");
        check("the popup", player.sendText(TextKind.POPUP, "popup"));
        check("the toast", player.sendToast("Well", "done"));
        player.sendTitle("Big", "small");
        player.sendActionBar("bar");
        check("the title", player.sendTitle("Timed", "sub", 1, 2, 3) && !player.sendTitle("Timed", "sub", -1, 2, 3));
        check("the sidebar",
                player.sendScoreboard("Title", List.of("one", "two")) && player.hasScoreboard()
                        && player.setScoreboardLine(1, "deux") && !player.setScoreboardLine(2, "x")
                        && player.removeScoreboard() && !player.hasScoreboard());
        int bar = player.addBossBar("Boss", HALF, 2);
        check("the boss bar",
                bar != 0 && player.updateBossBar(bar, "Weaker", 0.25f, 3) && player.removeBossBar(bar)
                        && !player.removeBossBar(bar));
        check("the hud",
                player.setHudVisible(false, HudElement.HOTBAR) && player.isHudElementHidden(HudElement.HOTBAR)
                        && player.setHudVisible(true) && !player.isHudElementHidden(HudElement.HOTBAR));
        is("the fog", player.pushFog("minecraft:fog_hell", "a"), 0);
        is("the fog taken", player.popFog("a"), Optional.of("minecraft:fog_hell"));
        check("no fog", !player.removeFog("a"));
        check("the camera",
                player.setCamera("minecraft:free", new Vec3(1, 110, 2), new Vec3(30, 90, 0), 1.5f, CameraEase.LINEAR)
                        && !player.setCamera("minecraft:nothing", 0, CameraEase.LINEAR));
        check("the facing",
                player.setCameraFacing("minecraft:free", pig, new Vec3(1, 105, 1), 0, CameraEase.LINEAR)
                        && player.setCameraFacing("minecraft:free", new Vec3(4, 100, 4), null, 0, CameraEase.LINEAR));
        check("the fade", player.fadeCamera(HALF, 1, 2, 0xff8000) && !player.fadeCamera(-1, 0, 0, 0));
        check("the view",
                player.setCameraFov(70, 1, CameraEase.LINEAR) && !player.setCameraFov(29, 0, CameraEase.LINEAR));
        check("attached", player.attachCamera(pig) && player.attachCamera(null));
        player.clearCamera();
        check("the shake", player.shakeCamera(2, 1.5f, CameraShake.ROTATIONAL) && player.stopCameraShake());
        player.playSound("random.levelup", new Vec3(1, 100, 2), HALF, 1.5f);
        player.stopSound("random.levelup");
        player.stopAllSounds();
        player.spawnParticle("minecraft:heart_particle", new Vec3(1, 101, 2));
        check("the music", player.playMusic("record.cat", HALF, 2, true, false) && player.stopMusic(1));
        check("the packet", player.sendPacket(44, new byte[] {1, 2, 3}) && player.sendCommands());
        check("the block",
                player.sendBlock(new BlockPos(5, 102, 5), "glass")
                        && !player.sendBlock(new BlockPos(5, 102, 5), "nothing")
                        && player.resetBlock(new BlockPos(5, 102, 5)));
        check("the form",
                player.sendForm("{\"type\":\"form\",\"title\":\"T\",\"content\":\"\",\"buttons\":[]}") != 0
                        && player.closeForms());
    }

    private void entities() {
        Level world = mPlugin.world();
        Player player = tester();
        Entity pig = world.spawnEntity("pig", new Vec3(6.5, 100, 6.5)).orElseThrow();
        check("alive", pig.valid() && pig.isAlive() && pig.asPlayer().isEmpty());
        is("the type", pig.type(), "minecraft:pig");
        is("the level", pig.level(), world);
        is("the place", pig.position(), new Vec3(6.5, 100, 6.5));
        is("the distance", pig.distanceSquared(player.entity()), 32.0);
        check("the box", pig.width() > 0 && pig.height() > 0);
        check("turned", pig.setRotation(10, 45) && pig.rotation().y() == 45 && pig.lookAt(new Vec3(6.5, 100, 16.5)));
        pig.setMotion(new Vec3(0.25, 0.5, 0));
        is("the motion", pig.motion(), new Vec3(0.25, 0.5, 0));
        check("pushed",
                pig.applyImpulse(new Vec3(0.25, 0, 0)) && pig.motion().x() == 0.5 && pig.applyKnockback(1, 0, 0.25));
        pig.teleport(new Vec3(7.5, 100, 6.5));
        check("moved",
                pig.position().x() == 7.5 && pig.teleport(new Vec3(6.5, 100, 6.5), world, new Vec3(20, 30, 30))
                        && pig.rotation().equals(new Vec3(20, 30, 30)));
        check("the maximum", pig.setMaxHealth(50) && pig.maxHealth() == 50);
        pig.setHealth(40);
        check("hit", pig.damage(4, "magic") && pig.health() == 36 && pig.immunityTicks() > 0);
        pig.setImmunityTicks(0);
        check("hit again", pig.immunityTicks() == 0 && pig.damage(4, "", player.entity()));
        pig.setOnFire(100);
        check("burning", pig.isOnFire());
        pig.setInvisible(true);
        check("invisible", pig.isInvisible());
        pig.setNameTag("Bacon");
        is("the tag", pig.nameTag(), "Bacon");
        check("the animation", pig.playAnimation("animation.pig.test"));
        check("the effect",
                pig.addEffect(EffectType.SPEED, 200, 1, false)
                        && pig.effect(EffectType.SPEED).orElseThrow().amplifier() == 1 && pig.effects().size() == 1
                        && pig.removeEffect(EffectType.SPEED) && pig.effects().isEmpty());
        pig.clearEffects();
        check("the attribute",
                pig.setAttribute("minecraft:movement", HALF)
                        && pig.attribute("minecraft:movement").orElseThrow().value() == HALF
                        && !pig.attributes().isEmpty());
        check("the data",
                mPlugin.data().set(pig, "key", "value") && mPlugin.data().get(pig, "key").equals(Optional.of("value"))
                        && mPlugin.data().keys(pig).equals(List.of("key")));
        byte[] saved = pig.nbt();
        check("saved",
                saved.length > 0 && mPlugin.data().remove(pig, "key") && pig.setNbt(saved)
                        && mPlugin.data().get(pig, "key").isPresent());
        check("the tags",
                pig.addTag("boss") && pig.hasTag("boss") && pig.tags().equals(List.of("boss"))
                        && pig.removeTag("boss"));

        Entity zombie = world.spawnEntity("zombie", new Vec3(9.5, 100, 6.5)).orElseThrow();
        check("the target",
                zombie.setAttackTarget(player.entity()) && zombie.attackTarget().orElseThrow().equals(player.entity())
                        && zombie.clearAttackTarget() && zombie.attackTarget().isEmpty());
        check("the equipment",
                zombie.setEquipment(EquipmentSlot.HEAD, item("iron_helmet", 1))
                        && zombie.equipment(EquipmentSlot.HEAD)
                                .orElseThrow()
                                .identifier()
                                .equals("minecraft:iron_helmet")
                        && zombie.clearEquipment(EquipmentSlot.HEAD));
        check("the state", player.entity().is(EntityState.ON_GROUND) && !player.entity().is(EntityState.SNEAKING));
        Entity boat = world.spawnEntity("boat", new Vec3(6.5, 100, 9.5)).orElseThrow();
        check("the ride",
                player.entity().mount(boat) && player.entity().vehicle().orElseThrow().equals(boat)
                        && boat.passengers().size() == 1);
        player.entity().dismount();
        boat.ejectPassengers();
        check("no ride", player.entity().vehicle().isEmpty());
        check("the component",
                zombie.setComponent("minecraft:scale", "{\"value\":2.0}") && zombie.hasComponent("minecraft:scale")
                        && zombie.ownComponents().equals(List.of("minecraft:scale"))
                        && zombie.ownComponent("minecraft:scale").isPresent()
                        && zombie.removeComponent("minecraft:scale"));
        Entity bee = world.spawnEntity("bee", new Vec3(6.5, 103, 6.5)).orElseThrow();
        check("the nectar",
                bee.setProperty("minecraft:has_nectar", "true")
                        && bee.property("minecraft:has_nectar").equals(Optional.of("true"))
                        && bee.resetProperty("minecraft:has_nectar"));
        check("no event", !bee.triggerEvent("minecraft:no_such_event"));
        is("a command", zombie.executeCommand("nosuchcommand"), -1);
        check("who draws",
                bee.isPluginDrawn() == false && !player.entity().setPluginDrawn(true)
                        && !player.entity().setSize(1, 1));
        Entity dropped =
                world.spawnItem(new Vec3(6.5, 101, 2.5), item("diamond", 3), new Vec3(0, 0.25, 0), 33).orElseThrow();
        is("the delay", dropped.pickupDelay(), 33);
        dropped.setPickupDelay(5);
        check("the diamonds", dropped.pickupDelay() == 5 && dropped.droppedItem().orElseThrow().count() == 3);
        zombie.kill();
        check("dead", !zombie.isAlive());
        bee.remove();
    }

    private void levels() throws Exception {
        Level world = mPlugin.world();
        BlockPos at = new BlockPos(5, 100, 5);
        check("the level", world.valid() && world.dimension() == Dimension.OVERWORLD && !world.name().isEmpty());
        check("the log", world.setBlock(at, "oak_log", "{\"pillar_axis\":\"x\"}") && !world.setBlock(at, "nothing"));
        is("the block", world.getBlock(at).name(), "minecraft:oak_log");
        is("its states", world.blockStates(at), "{\"pillar_axis\":\"x\"}");
        BlockPos stairs = new BlockPos(3, 100, 9);
        check("the water",
                world.setBlock(stairs, "oak_stairs") && world.setBlockAtLayer(stairs, 1, "water", "")
                        && world.blockAtLayer(stairs, 1).orElseThrow().name().equals("minecraft:water"));
        check("broken", world.breakBlock(at, true) && !world.breakBlock(at));
        Level nether = mPlugin.server().level(Dimension.NETHER).orElseThrow();
        check("the nether", nether.loadChunk(3, 3) && nether.isChunkLoaded(3, 3));
        check("the chunks", world.isChunkLoaded(0, 0) && !world.isChunkLoaded(90, 90));
        is("the top", world.highestBlockY(1, 1), 99);
        is("the solid top", world.topBlockY(1, 1, true), OptionalInt.of(99));
        check("the bounds", world.minHeight() == -64 && world.maxHeight() == 319);
        check("the biome", world.biome(new BlockPos(1, 100, 1)).startsWith("minecraft:"));
        check("the light",
                world.skyLightLevel(new BlockPos(5, 200, 5)) == 15
                        && world.lightLevel(new BlockPos(5000, 100, 5)) == -1);
        world.setTime(6000);
        is("the time", world.time(), 6000L);
        world.setRaining(true);
        world.setThundering(true);
        check("the weather", world.isRaining() && world.isThundering());
        world.setThundering(false);
        world.setRaining(false);
        check("the spawn", world.setSpawnPosition(new BlockPos(300, 70, 300)) && world.spawnPosition().x() == 300);
        check("the rules",
                world.gameRules().size() > 20 && world.setGameRule("keepinventory", "true")
                        && world.gameRule("keepinventory").equals(Optional.of("true")));

        Entity pig = world.spawnEntity("pig", new Vec3(10.5, 100, 2.5)).orElseThrow();
        is("the ray",
                world.raycastBlock(new Vec3(8.5, 105, 8.5), new Vec3(0, -3, 0), 20, false, false)
                        .orElseThrow()
                        .distance(),
                5.0);
        is("the pig hit",
                world.raycastEntity(new Vec3(6.5, 100.4, 2.5), new Vec3(1, 0, 0), 10, null).orElseThrow().entity(),
                pig);
        is("the box", world.entitiesInBox(new Vec3(10, 100, 2), new Vec3(11, 101, 3)), List.of(pig));
        is("the query", world.queryEntities(EntityQuery.all().withType("pig")), List.of(pig));
        check("everybody", world.entities().size() >= 2);
        check("the slab", world.setBlock(new BlockPos(5, 101, 5), "smooth_stone_slab"));
        is("its box", world.collisionBoxes(new Vec3(5, 101, 5), new Vec3(6, 102, 6)).get(0).max().y(), 101.5);

        BlockPos low = new BlockPos(8, 110, 8);
        BlockPos high = new BlockPos(10, 112, 10);
        BlockFilter stone = new BlockFilter(List.of("stone"), List.of(), false);
        is("filled", world.fillBlocks(low, high, "stone"), 27L);
        is("found", world.blocks(low, high, stone).size(), 27);
        check("moved",
                world.cloneBlocks(low, high, new BlockPos(12, 110, 12), CloneMode.MOVE, stone)
                        && world.blocks(low, high, stone).isEmpty());
        BlockPos chest = new BlockPos(6, 100, 6);
        check("the chest",
                world.setBlock(chest, "chest") && world.containerSize(chest) == 27
                        && world.setContainerItem(chest, 26, item("diamond", 9))
                        && world.containerItem(chest, 26).orElseThrow().count() == 9
                        && world.clearContainerItem(chest, 26));
        BlockPos sign = new BlockPos(8, 100, 6);
        check("the sign",
                world.setBlock(sign, "standing_sign") && world.setSignText(sign, "back", SignSide.BACK)
                        && world.signText(sign, SignSide.BACK).equals(Optional.of("back"))
                        && world.signText(chest).isEmpty());
        world.dropItem(new Vec3(2.5, 101, 9.5), item("emerald", 1));
        world.playSound("mob.wolf.bark", new Vec3(3, 100, 3));
        world.spawnParticle("minecraft:lava_particle", new Vec3(3, 100, 3));
        check("the structure",
                world.saveStructure("surfacejava:one", sign, sign, false, false)
                        && mPlugin.server().structures().equals(List.of("surfacejava:one"))
                        && world.placeStructure(
                                "surfacejava:one", new BlockPos(4, 120, 4), QUARTER_TURN, Mirror.NONE, false, 1)
                        && mPlugin.server().deleteStructure("surfacejava:one"));
        Path file = Files.createTempFile("surface", ".mcstructure");
        Files.write(file, new byte[] {1, 2, 3});
        check("no structure",
                !world.importStructure("surfacejava:bad", new byte[] {1, 2, 3}, false)
                        && !world.loadStructureFile("surfacejava:bad", file, false)
                        && !world.deleteStructure("surfacejava:bad"));
        Files.delete(file);
        check("the area",
                world.addTickingArea("farm", new BlockPos(0, 0, 0), new BlockPos(31, 0, 31), false)
                        && world.tickingAreas().equals(List.of("farm")) && world.removeTickingArea("farm"));
        is("the loot", world.blockLoot(new BlockPos(5, 99, 5), item("iron_pickaxe", 1)).get(0).identifier(),
                "minecraft:cobblestone");
        check("the dungeon",
                !mPlugin.server().lootFromTable("loot_tables/chests/simple_dungeon", null).isEmpty()
                        && mPlugin.server().lootFromEntityType("no_such_entity", null).isEmpty());
        check("the dirt", world.setBlock(new BlockPos(10, 100, 10), "dirt"));
        world.createExplosion(new Vec3(10.5, 101.5, 10.5), 3);
        is("the crater", world.blockName(new BlockPos(10, 100, 10)), "minecraft:air");
        world.strikeLightning(new Vec3(12.5, 100, 2.5));
    }

    private void worlds() {
        Server server = mPlugin.server();
        is("the worlds", server.worlds(), List.of(server.defaultWorld()));
        check("made", server.createWorld("Flat", "flat", "7") && !server.createWorld("Flat", "flat", "7"));
        check("the level",
                server.level("Flat", Dimension.THE_END).isPresent()
                        && server.level("None", Dimension.THE_END).isEmpty());
        check("unloaded", server.unloadWorld("Flat") && !server.unloadWorld("None"));
        check("no world", !server.loadWorld("None"));
    }

    private void items() {
        check("nothing", Item.create("nothing").isEmpty() && Item.create("stone", 0).isEmpty());
        Item sword = item("diamond_sword", 1);
        check("the sword",
                sword.valid() && sword.owned() && !sword.isEmpty()
                        && sword.identifier().equals("minecraft:diamond_sword"));
        check("its limits",
                sword.maxStackSize() == 1 && sword.maxDurability() == 1561 && sword.networkIds().item() != 0);
        sword.setDamage(40);
        is("the wear", sword.damage(), 40);
        sword.setCustomName("Excalibur");
        check("the name", sword.hasCustomName() && sword.customName().equals("Excalibur"));
        sword.setLore(List.of("one", "", "three"));
        is("the lore", sword.lore(), List.of("one", "", "three"));
        check("the enchantment", sword.canEnchant(9, 5) && !sword.canEnchant(9, 6));
        sword.setEnchantmentLevel(9, 3);
        is("the sharpness", sword.enchantmentLevel(9), 3);
        check("the data",
                mPlugin.data().set(sword, "key", "value")
                        && mPlugin.data().get(sword, "key").equals(Optional.of("value"))
                        && mPlugin.data().keys(sword).equals(List.of("key")));
        byte[] tag = sword.nbt();
        check("the tag",
                tag.length > 0 && sword.setNbt(new byte[0]) && !sword.hasCustomName() && sword.setNbt(tag)
                        && sword.hasCustomName() && mPlugin.data().remove(sword, "key"));
        check("the flags",
                sword.setUnbreakable(true) && sword.unbreakable() && !sword.keepOnDeath()
                        && sword.setKeepOnDeath(true));
        check("the lock", sword.setLockMode(ItemLock.SLOT) && sword.lockMode() == ItemLock.SLOT);
        check("the blocks",
                sword.setBlockList(ItemBlockList.CAN_DESTROY, List.of("stone", "dirt"))
                        && sword.blockList(ItemBlockList.CAN_DESTROY)
                                .equals(List.of("minecraft:stone", "minecraft:dirt")));
        Item helmet = item("leather_helmet", 1);
        check("the colour",
                helmet.dyeColor().isEmpty() && helmet.setDyeColor(0x112233)
                        && helmet.dyeColor().getAsInt() == 0x112233);
        Item stone = item("stone", 5);
        Item copy = stone.copy().orElseThrow();
        stone.setCount(1);
        check("the copy", copy.count() == 5 && stone.count() == 1);
        stone.close();
        check("closed", !stone.valid());
    }

    private void scoreboard() {
        Scoreboard board = mPlugin.server().scoreboard();
        Entity body = tester().entity();
        check("the objective", board.addObjective("kills", "Kills") && !board.addObjective("kills", "Kills"));
        check("its name",
                board.objectives().equals(List.of("kills")) && board.displayName("kills").equals(Optional.of("Kills")));
        check("the score",
                board.score("kills", body).isEmpty() && board.setScore("kills", body, 7)
                        && board.score("kills", body).getAsInt() == 7);
        check("the ghost", board.setScore("kills", "Ghost", -3) && board.score("kills", "Ghost").getAsInt() == -3);
        is("the scores", board.scores("kills").size(), 2);
        check("who", board.scores("kills").stream().anyMatch(score -> score.entity().isPresent()));
        check("shown",
                board.setDisplay(DisplaySlot.SIDEBAR, "kills")
                        && board.displayed(DisplaySlot.SIDEBAR).equals(Optional.of("kills")));
        board.clearDisplay(DisplaySlot.SIDEBAR);
        check("hidden", board.displayed(DisplaySlot.SIDEBAR).isEmpty());
        check("reset",
                board.resetScore("kills", body) && board.resetScore("kills", "Ghost")
                        && board.removeObjective("kills"));
    }

    private void messages() {
        Player player = tester();
        check("the texts", mPlugin.translations().add("en_US", "surfacejava.hi=Hello %1$s\n"));
        Translatable hello = Translatable.server("surfacejava.hi", "Ann");
        is("the text", hello.translate("en_US"), "Hello Ann");
        check("sent", player.sendTranslated(hello) && mPlugin.server().broadcastTranslated(hello));
        check("the channel",
                mPlugin.channels().add("staff", "surfacejava.staff", "[S] ")
                        && mPlugin.channels().names().equals(List.of("staff")));
        check("joined", mPlugin.channels().addPlayer("staff", player) && mPlugin.channels().hasPlayer("staff", player));
        is("reached", mPlugin.channels().send("staff", "to the staff"), 1);
        is("translated", mPlugin.channels().sendTranslated("staff", hello), 1);
        check("speaks",
                player.setChatChannel("staff") && player.chatChannel().equals("staff") && player.setChatChannel(""));
        check("left", mPlugin.channels().removePlayer("staff", player) && mPlugin.channels().remove("staff"));
    }

    private void callbacks() {
        Player player = tester();
        check("the command", mPlugin.commands().add("probe", "Probes", "/probe", context -> {
            mCalls.add(context.senderName() + context.arguments() + context.rest(1) + context.player().isPresent()
                    + context.hasPermission("surfacejava.none"));
            context.reply("answer");
            return context.replyTranslated(Translatable.vanilla("item.diamond.name"));
        }, CommandPermission.ANY));
        check("the overload",
                mPlugin.commands().addOverload("probe",
                        List.of(CommandParameter.choice("mode", List.of("one", "two")),
                                CommandParameter.optional("text", CommandParamType.RAWTEXT))));
        check("it runs", player.executeCommand("probe one two three"));
        is("the sender", mCalls, List.of("Tester[one, two, three]two threetruefalse"));
        mCalls.clear();
        check("the alias", mPlugin.commands().setAliases("probe", List.of("pr")) && player.executeCommand("pr one"));
        mCalls.clear();
        check("the node",
                mPlugin.permissions().add("surfacejava.probe", PermissionDefault.FALSE)
                        && mPlugin.commands().setPermission("probe", "surfacejava.probe")
                        && !player.executeCommand("probe one"));
        check("the console", !mPlugin.commands().execute("nosuchcommand"));

        check("the service",
                mPlugin.services().provide("surfacejava:echo", request -> "<" + request + ">")
                        && mPlugin.services().has("surfacejava:echo")
                        && mPlugin.services().provider("surfacejava:echo").equals(Optional.of("SurfaceJava")));
        is("its answer", mPlugin.services().call("surfacejava:echo", "hi"), Optional.of("<hi>"));
        mPlugin.services().withdraw("surfacejava:echo");
        check("withdrawn", mPlugin.services().call("surfacejava:echo", "hi").isEmpty());
        check("the service of values", mPlugin.services().provideValues("surfacejava:values", arguments ->
                arguments.get(0, String.class).orElse("none") + arguments.integer(1).orElse(0)
                        + arguments.number(2).orElse(0)
                        + Arrays.toString(arguments.get(3, int[].class).orElse(new int[0]))));
        is("its answer to values",
                mPlugin.services().call("surfacejava:values", String.class, "é", 5L, 1.5f, new int[]{1, 2}),
                Optional.of("é51.5[1, 2]"));
        is("its answer to a text", mPlugin.services().call("surfacejava:values", "hi"), Optional.of("hi00.0[]"));
        is("another type", mPlugin.services().call("surfacejava:values", Long.class, "hi"), Optional.empty());
        mPlugin.services().withdraw("surfacejava:values");
        long news = mPlugin.services().on("surfacejava:news", event -> {
            mCalls.add(event.name() + " " + event.data() + " " + event.source());
            event.setData("changed");
            event.cancel();
        });
        is("the news", mPlugin.services().fire("surfacejava:news", "fresh", true).data(), "changed");
        is("heard", mCalls, List.of("surfacejava:news fresh SurfaceJava"));
        mCalls.clear();
        mPlugin.services().off(news);
        mFood = mPlugin.events().on(PlayerFoodChangeEvent.class, event -> mCalls.add("food"));
        check("the events", mFood != 0);
        mPlugin.events().off(mFood);
        check("the tasks", mPlugin.scheduler().delay(1, () -> mCalls.add("task")) != 0);
        mPlugin.scheduler().cancel(mPlugin.scheduler().repeat(1, () -> mCalls.add("never")));
    }

    private void content() {
        mCalls.clear();
        CustomItem wand =
                new CustomItem("surfacejava:wand")
                        .displayName("Wand")
                        .maxStackSize(12)
                        .maxDurability(31)
                        .onUse((player, item) -> mCalls.add("use"))
                        .onUseOnBlock((player, item, position,
                                              face) -> mCalls.add("use on block " + text(position) + " " + face));
        check("the wand", mPlugin.content().item(wand) && !mPlugin.content().item(wand));
        is("its name", mPlugin.server().itemInfo("surfacejava:wand").orElseThrow().name(), "Wand");
        check("the snack",
                mPlugin.content().item(
                        new CustomItem("surfacejava:snack").components("{\"minecraft:food\":{\"nutrition\":4}}")));
        is("its food", mPlugin.server().itemInfo("surfacejava:snack").orElseThrow().nutrition(), 4);
        check("the lamp",
                mPlugin.content().block(new CustomBlock("surfacejava:lamp")
                                .displayName("Lamp")
                                .lightEmission(9)
                                .onInteract((player, position,
                                                    face) -> mCalls.add("interact " + text(position) + " " + face))
                                .onBreak((player, position) -> mCalls.add("break " + text(position)))));
        check("the ice",
                mPlugin.content().block(
                        new CustomBlock("surfacejava:ice").components("{\"minecraft:light_emission\":3}")));
        is("its light", mPlugin.server().blockInfo("surfacejava:ice").orElseThrow().lightEmission(), 3);
        check("the ghost",
                mPlugin.content().entity(new CustomEntity("surfacejava:ghost")
                                .width(1)
                                .height(2)
                                .maxHealth(33)
                                .onTick(entity -> mCalls.add("tick " + entity.type()))
                                .onInteract((entity, player) -> mCalls.add("touch " + player.name()))));
        check("the boss",
                mPlugin.content().entity(new CustomEntity("surfacejava:boss")
                                .components("{\"minecraft:health\":{\"value\":60,\"max\":80}}")));
        Entity boss = mPlugin.world().spawnEntity("surfacejava:boss", new Vec3(6.5, 100, 2.5)).orElseThrow();
        is("its health", boss.maxHealth(), 80f);
        Entity ghost = mPlugin.world().spawnEntity("surfacejava:ghost", new Vec3(12.5, 100, 2.5)).orElseThrow();
        check("its size",
                ghost.setSize(3, HALF) && ghost.width() == 3 && ghost.setPluginDrawn(true) && ghost.isPluginDrawn());
        check("no pack",
                !mPlugin.replaceResourcePacks(
                        List.of(new ResourcePack("none".getBytes(StandardCharsets.UTF_8), "")), true));
    }

    private static String text(BlockPos position) {
        return position.x() + " " + position.y() + " " + position.z();
    }

    private void maps() {
        Level world = mPlugin.world();
        byte[] red = new byte[128 * 128 * 4];
        Arrays.fill(red, (byte) 0xff);
        long map = ImageMaps.create(world, red);
        check("the map", ImageMaps.isImageMap(world, map) && tester().giveMap(map));
        check("no map", ImageMaps.create(world, new byte[3]) == -1 && !ImageMaps.lastError().isEmpty());
        check("the area",
                ImageMaps.update(world, map, 120, 0, 8, 2, new byte[8 * 2 * 4])
                        && !ImageMaps.update(world, map, 121, 0, 8, 2, new byte[8 * 2 * 4]));
        ImageMapGrid grid = ImageMaps.create(world, new byte[64 * 32 * 4], 64, 32, 2, 1, ImageFit.STRETCH);
        check("the grid", grid.columns() == 2 && grid.rows() == 1 && grid.ids().length == 2);
        check("no png", ImageMaps.createFromPng(world, new byte[3]).isEmpty());
        check("the wall",
                world.setBlock(new BlockPos(4, 101, 10), "stone") && world.setBlock(new BlockPos(5, 101, 10), "stone"));
        check("hung: " + ImageMaps.lastError(),
                ImageMaps.place(world, new BlockPos(5, 101, 9), WallFacing.NORTH, grid, true)
                        || ImageMaps.place(world, new BlockPos(4, 101, 9), WallFacing.NORTH, grid, true));
        check("removed", ImageMaps.remove(world, map) && !ImageMaps.isImageMap(world, map));
    }

    private void middlewares() {
        mWaiting = new CompletableFuture<>();
        long all = mPlugin.middlewares().add(Middleware.onPackets("chat", context -> mWaiting, 9));
        check("the middleware", all != 0 && mPlugin.middlewares().remove(all) && !mPlugin.middlewares().remove(all));
        check("the player's", mPlugin.middlewares().add(tester(), Middleware.onPackets("chat", context -> {
            mCalls.add(context.playerId() + " " + context.packetId() + " " + (context.data().length > 0));
            return mWaiting;
        }, 9)) != 0);
    }

    // keeps what is offered, and asks for it
    private void offer() {
        mPlugin.events().on(PlayerResourcePackOfferEvent.class, event -> {
            List<PlayerResourcePackOfferEvent.OfferEntry> kept = new ArrayList<>();
            for (PlayerResourcePackOfferEvent.OfferedPack pack : event.packs()) {
                kept.add(PlayerResourcePackOfferEvent.OfferEntry.keep(pack.id()));
            }
            check("the offer", event.replaceOffer(kept, event.required()));
        });
    }
}
