#include "Scripting/BehaviorPackManager.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/LevelGen/DimensionFactory.h"
#include "World/Level/LevelGen/GeneratorChunkSource.h"
#include "World/Level/LevelGen/Overworld/Feature/OverworldRulePlacer.h"
#include "World/Level/Structure/McStructure.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool chunkContains(const LevelChunk &chunk, const std::string &name) {
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z) {
                for (int32_t y = LevelChunk::MIN_Y; y <= LevelChunk::MAX_Y; ++y) {
                    if (chunk.getBlock(x, y, z).mName == name)
                        return true;
                }
            }
        }
        return false;
    }

    bool hasBlockAt(const LevelChunk &chunk, const std::string &name, int32_t x, int32_t z) {
        for (int32_t y = LevelChunk::MIN_Y; y <= LevelChunk::MAX_Y; ++y) {
            if (chunk.getBlock(x, y, z).mName == name)
                return true;
        }
        return false;
    }

    void writeManifest(const std::filesystem::path &pack) {
        std::ofstream(pack / "manifest.json") << R"({
            "format_version": 2,
            "header": {"name": "Features", "uuid": "8f7f4ab1-2b4e-4e8e-9a2e-6c1f5d0b3a11", "version": [1, 0, 0]},
            "modules": [{"type": "data", "uuid": "3d0a9c7e-91f2-4b6c-8e5d-a7b2c1d0e9f2", "version": [1, 0, 0]}]
        })";
    }

    const auto RULE = R"({
        "format_version": "1.21.20",
        "minecraft:feature_rules": {
            "description": {"identifier": "example:%1", "places_feature": "example:%2"},
            "conditions": {"placement_pass": "%3",
                "minecraft:biome_filter": {"test": "has_biome_tag", "value": "example_features"}},
            "distribution": {"iterations": 1, "x": %4, "y": "%5", "z": 8}
        }
    })";

    void writeRule(const std::filesystem::path &pack, const std::string &name, const std::string &feature,
                   const std::string &pass, int32_t x, const std::string &y) {
        std::string body = RULE;
        body.replace(body.find("%1"), 2, name);
        body.replace(body.find("%2"), 2, feature);
        body.replace(body.find("%3"), 2, pass);
        body.replace(body.find("%4"), 2, std::to_string(x));
        body.replace(body.find("%5"), 2, y);
        std::ofstream(pack / "feature_rules" / (name + ".json")) << body;
    }

    void writeFeaturePack(const std::filesystem::path &pack) {
        for (const char *folder: {"biomes", "features", "feature_rules"})
            std::filesystem::create_directories(pack / folder);
        writeManifest(pack);
        // a tags-only override of every biome so the rules match wherever the chunk lands
        for (const std::string &name: BiomeChunkGenDataRegistry::getBiomeNames()) {
            std::ofstream(pack / "biomes" / (name + ".json")) << R"({
                "format_version": "1.26.30",
                "minecraft:biome": {
                    "description": {"identifier": ")" << name << R"("},
                    "components": {"minecraft:tags": {"tags": ["example_features"]}}
                }
            })";
        }

        std::ofstream(pack / "features" / "tree.json") << R"({
            "format_version": "1.21.20",
            "minecraft:tree_feature": {
                "description": {"identifier": "example:test_tree"},
                "may_grow_on": ["minecraft:grass_block", "minecraft:dirt", "minecraft:podzol", "minecraft:stone",
                                 "minecraft:sand", "minecraft:gravel", "minecraft:iron_block"],
                "may_replace": ["minecraft:air", "minecraft:sea_lantern", "minecraft:coal_block"],
                "may_grow_through": ["minecraft:air", "minecraft:sea_lantern", "minecraft:coal_block"],
                "trunk": {
                    "trunk_height": {"range_min": 4, "range_max": 7},
                    "trunk_block": "minecraft:quartz_pillar"
                },
                "canopy": {
                    "canopy_offset": {"range_min": -3, "range_max": 1},
                    "min_width": 1,
                    "canopy_slope": [2, 1],
                    "variation_chance": [[1, 2], [1, 2], [1, 2], [1, 1]],
                    "leaf_block": "minecraft:sea_lantern"
                }
            }
        })";
        writeRule(pack, "tree", "test_tree", "after_surface_pass", 8, "query.heightmap(variable.worldx, variable.worldz)");

        std::ofstream(pack / "features" / "patch.json") << R"({
            "format_version": "1.21.20",
            "minecraft:vegetation_patch_feature": {
                "description": {"identifier": "example:patch"},
                "replaceable_blocks": ["minecraft:grass_block", "minecraft:dirt", "minecraft:stone", "minecraft:podzol",
                                 "minecraft:sand", "minecraft:gravel"],
                "ground_block": "minecraft:iron_block",
                "surface": "floor",
                "depth": {"range_min": 2, "range_max": 4},
                "extra_deep_block_chance": 0.5,
                "horizontal_radius": {"range_min": 2, "range_max": 4},
                "extra_edge_column_chance": 0.5,
                "vertical_range": 10,
                "vegetation_chance": 1.0,
                "vegetation": ["minecraft:coal_block"],
                "waterlogged": false
            }
        })";
        writeRule(pack, "patch", "patch", "after_surface_pass", 10,
                  "query.heightmap(variable.worldx, variable.worldz)");

        std::ofstream(pack / "features" / "plant.json") << R"({
            "format_version": "1.21.20",
            "minecraft:growing_plant_feature": {
                "description": {"identifier": "example:plant"},
                "growth_direction": "UP",
                "height_distribution": [[{"range_min": 1, "range_max": 3}, 1]],
                "body_blocks": ["minecraft:clay"],
                "head_blocks": ["minecraft:bricks"],
                "allow_water": false
            }
        })";
        std::ofstream(pack / "feature_rules" / "plant.json") << R"({
            "format_version": "1.21.20",
            "minecraft:feature_rules": {
                "description": {"identifier": "example:plant", "places_feature": "example:plant"},
                "conditions": {"placement_pass": "before_sky_pass",
                    "minecraft:biome_filter": {"test": "has_biome_tag", "value": "example_features"}},
                "distribution": {"iterations": 3,
                    "x": {"distribution": "uniform", "extent": [6, 10]}, "y": 21, "z": 8}
            }
        })";

        std::ofstream(pack / "features" / "geode.json") << R"({
            "format_version": "1.21.20",
            "minecraft:geode_feature": {
                "description": {"identifier": "example:geode"},
                "filler": "minecraft:air",
                "inner_layer": "minecraft:diamond_block",
                "alternate_inner_layer": "minecraft:diamond_block",
                "middle_layer": "minecraft:emerald_block",
                "outer_layer": "minecraft:obsidian",
                "inner_placements": [],
                "use_potential_placements_chance": 0.0,
                "use_alternate_layer0_chance": 0.0,
                "placements_require_layer0_alternate": false,
                "invalid_blocks_threshold": 64,
                "min_outer_wall_distance": 4,
                "max_outer_wall_distance": 7,
                "min_distribution_points": 3,
                "max_distribution_points": 5,
                "min_point_offset": 1,
                "max_point_offset": 3,
                "max_radius": 6,
                "crack_point_offset": 2.0,
                "generate_crack_chance": 0.95,
                "base_crack_size": 2.0,
                "noise_multiplier": 0.025
            }
        })";
        writeRule(pack, "geode", "geode", "underground_pass", 8, "20");

        std::ofstream(pack / "features" / "lichen.json") << R"({
            "format_version": "1.21.20",
            "minecraft:multiface_feature": {
                "description": {"identifier": "example:lichen"},
                "places_block": "minecraft:glow_lichen",
                "search_range": 4,
                "chance_of_spreading": 1.0,
                "can_place_on_floor": true,
                "can_place_on_ceiling": true,
                "can_place_on_wall": true
            }
        })";
        writeRule(pack, "lichen", "lichen", "after_underground_pass", 0, "0");
        std::ofstream(pack / "feature_rules" / "lichen.json") << R"({
            "format_version": "1.21.20",
            "minecraft:feature_rules": {
                "description": {"identifier": "example:lichen", "places_feature": "example:lichen"},
                "conditions": {"placement_pass": "after_underground_pass",
                    "minecraft:biome_filter": {"test": "has_biome_tag", "value": "example_features"}},
                "distribution": {"iterations": 3,
                    "x": {"distribution": "uniform", "extent": [6, 10]}, "y": 21, "z": 8}
            }
        })";

        std::ofstream(pack / "features" / "attached.json") << R"({
            "format_version": "1.21.20",
            "minecraft:single_block_feature": {
                "description": {"identifier": "example:attached"},
                "places_block": "minecraft:crafting_table",
                "may_replace": ["minecraft:air"],
                "may_attach_to": {"bottom": ["minecraft:glow_lichen", "minecraft:diamond_block",
                                                 "minecraft:emerald_block"]}
            }
        })";
        std::ofstream(pack / "feature_rules" / "attached.json") << R"({
            "format_version": "1.21.20",
            "minecraft:feature_rules": {
                "description": {"identifier": "example:attached", "places_feature": "example:attached"},
                "conditions": {"placement_pass": "final_pass",
                    "minecraft:biome_filter": {"test": "has_biome_tag", "value": "example_features"}},
                "distribution": {"iterations": 24,
                    "x": {"distribution": "uniform", "extent": [5, 11]},
                    "y": {"distribution": "uniform", "extent": [17, 23]}, "z": 8}
            }
        })";

        std::ofstream(pack / "features" / "pick.json") << R"({
            "format_version": "1.21.20",
            "minecraft:weighted_random_feature": {
                "description": {"identifier": "example:pick"},
                "features": [["example:ore_a", 1], ["example:ore_b", 1]]
            }
        })";
        for (const auto &[name, block]: {std::pair<std::string, std::string>{"ore_a", "diamond_ore"},
                                         std::pair<std::string, std::string>{"ore_b", "gold_ore"}}) {
            std::ofstream(pack / "features" / (name + ".json")) << R"({
                "format_version": "1.21.20",
                "minecraft:single_block_feature": {
                    "description": {"identifier": "example:)" << name << R"("},
                    "places_block": "minecraft:)" << block << R"(",
                    "may_replace": ["minecraft:air"]
                }
            })";
        }
        std::ofstream(pack / "features" / "picks.json") << R"({
            "format_version": "1.21.20",
            "minecraft:scatter_feature": {
                "description": {"identifier": "example:picks"},
                "places_feature": "example:pick",
                "distribution": {"iterations": 3, "x": 4, "y": 300, "z": 4}
            }
        })";
        writeRule(pack, "picks", "picks", "before_sky_pass", 4, "0");

        // a scatter that loops on itself and one that loops through another feature
        std::ofstream(pack / "features" / "loop_self.json") << R"({
            "format_version": "1.21.20",
            "minecraft:scatter_feature": {
                "description": {"identifier": "example:loop_self"},
                "places_feature": "example:loop_self",
                "distribution": {"iterations": 1, "x": 0, "y": 0, "z": 0}
            }
        })";
        std::ofstream(pack / "features" / "loop_a.json") << R"({
            "format_version": "1.21.20",
            "minecraft:scatter_feature": {
                "description": {"identifier": "example:loop_a"},
                "places_feature": "example:loop_b",
                "distribution": {"iterations": 1, "x": 0, "y": 0, "z": 0}
            }
        })";
        std::ofstream(pack / "features" / "loop_b.json") << R"({
            "format_version": "1.21.20",
            "minecraft:scatter_feature": {
                "description": {"identifier": "example:loop_b"},
                "places_feature": "example:loop_a",
                "distribution": {"iterations": 1, "x": 0, "y": 0, "z": 0}
            }
        })";
        writeRule(pack, "loops", "loop_self", "final_pass", 2, "2");
        writeRule(pack, "loops2", "loop_a", "final_pass", 3, "2");

        // conditional_list: the first entry always passes, the fallback stays behind it
        for (const auto &[name, block]: {std::pair<std::string, std::string>{"melon", "melon"},
                                         std::pair<std::string, std::string>{"pumpkin", "carved_pumpkin"}}) {
            std::ofstream(pack / "features" / (name + ".json")) << R"({
                "format_version": "1.21.20",
                "minecraft:single_block_feature": {
                    "description": {"identifier": "example:)" << name << R"("},
                    "places_block": "minecraft:)" << block << R"(",
                    "may_replace": ["minecraft:air", "minecraft:grass_block", "minecraft:snow_layer",
                                     "minecraft:tallgrass", "minecraft:grass", "minecraft:coal_block",
                                     "minecraft:sea_lantern"]
                }
            })";
        }
        std::ofstream(pack / "features" / "cond.json") << R"({
            "format_version": "1.26.50",
            "minecraft:conditional_list": {
                "description": {"identifier": "example:cond"},
                "conditional_features": [
                    {"places_feature": "example:melon", "condition": "1"},
                    {"places_feature": "example:pumpkin"}
                ]
            }
        })";
        writeRule(pack, "cond", "cond", "before_sky_pass", 12, "query.heightmap(variable.worldx, variable.worldz)");

        // condition_success skips what fails and ends on the first condition that passes
        for (const auto &[name, block]: {std::pair<std::string, std::string>{"never", "purple_wool"},
                                         std::pair<std::string, std::string>{"passed", "purpur_block"},
                                         std::pair<std::string, std::string>{"behind", "pink_wool"}}) {
            std::ofstream(pack / "features" / (name + ".json")) << R"({
                "format_version": "1.21.20",
                "minecraft:single_block_feature": {
                    "description": {"identifier": "example:)" << name << R"("},
                    "places_block": "minecraft:)" << block << R"("
                }
            })";
        }
        std::ofstream(pack / "features" / "cond_first.json") << R"({
            "format_version": "1.26.50",
            "minecraft:conditional_list": {
                "description": {"identifier": "example:cond_first"},
                "early_out_scheme": "condition_success",
                "conditional_features": [
                    {"places_feature": "example:never", "condition": "0"},
                    {"places_feature": "example:passed", "condition": "1"},
                    {"places_feature": "example:behind", "condition": "1"}
                ]
            }
        })";
        writeRule(pack, "cond_first", "cond_first", "final_pass", 1, "300");

        // one side of bedrock asked, none in the sky: not placed
        std::ofstream(pack / "features" / "sided.json") << R"({
            "format_version": "1.21.40",
            "minecraft:single_block_feature": {
                "description": {"identifier": "example:sided"},
                "places_block": "minecraft:cyan_wool",
                "may_attach_to": {"min_sides_must_attach": 1, "sides": ["minecraft:bedrock"]}
            }
        })";
        writeRule(pack, "sided", "sided", "final_pass", 2, "300");

        // a patch whose vegetation is the patch itself
        std::ofstream(pack / "features" / "loop_patch.json") << R"({
            "format_version": "1.21.20",
            "minecraft:vegetation_patch_feature": {
                "description": {"identifier": "example:loop_patch"},
                "replaceable_blocks": ["minecraft:grass_block", "minecraft:dirt", "minecraft:stone", "minecraft:sand",
                                 "minecraft:gravel", "minecraft:netherite_block"],
                "ground_block": "minecraft:netherite_block",
                "vegetation_feature": "example:loop_patch",
                "surface": "floor",
                "depth": {"range_min": 1, "range_max": 2},
                "horizontal_radius": {"range_min": 2, "range_max": 3},
                "extra_edge_column_chance": 0.5,
                "vertical_range": 10,
                "vegetation_chance": 1.0
            }
        })";
        writeRule(pack, "loop_patch", "loop_patch", "final_pass", 8,
                  "query.heightmap(variable.worldx, variable.worldz)");

        // a geode with buds on the inside
        std::ofstream(pack / "features" / "budding.json") << R"({
            "format_version": "1.21.20",
            "minecraft:geode_feature": {
                "description": {"identifier": "example:budding"},
                "filler": "minecraft:air",
                "inner_layer": "minecraft:red_wool",
                "alternate_inner_layer": "minecraft:red_wool",
                "middle_layer": "minecraft:orange_wool",
                "outer_layer": "minecraft:yellow_wool",
                "inner_placements": ["minecraft:large_amethyst_bud"],
                "use_potential_placements_chance": 1.0,
                "use_alternate_layer0_chance": 0.0,
                "placements_require_layer0_alternate": false,
                "invalid_blocks_threshold": 64,
                "min_outer_wall_distance": 4,
                "max_outer_wall_distance": 7,
                "min_distribution_points": 3,
                "max_distribution_points": 5,
                "min_point_offset": 1,
                "max_point_offset": 3,
                "max_radius": 6,
                "crack_point_offset": 2.0,
                "noise_multiplier": 0.025
            }
        })";
        writeRule(pack, "budding", "budding", "underground_pass", 8, "-20");

        // multipart_block_column: a base, a frustum and the tip on top
        std::ofstream(pack / "features" / "column.json") << R"({
            "format_version": "1.13.0",
            "minecraft:multipart_block_column_feature": {
                "description": {"identifier": "example:column"},
                "tip_block": "minecraft:glowstone",
                "frustum_block": "minecraft:gold_block",
                "base_block": "minecraft:diamond_block",
                "height_range": {"range_min": 3, "range_max": 4},
                "direction": "UP",
                "may_place_on": ["minecraft:grass_block", "minecraft:dirt", "minecraft:stone", "minecraft:podzol",
                                 "minecraft:sand", "minecraft:gravel"],
                "may_replace": ["minecraft:air", "minecraft:grass_block", "minecraft:coal_block",
                                 "minecraft:sea_lantern", "minecraft:snow_layer", "minecraft:tallgrass"]
            }
        })";
        writeRule(pack, "column", "column", "before_sky_pass", 3,
                  "query.heightmap(variable.worldx, variable.worldz)");

        // may_not_attach_to accepts the denylist, enforce_placement_rules drops the feature
        std::ofstream(pack / "features" / "denied.json") << R"({
            "format_version": "1.21.40",
            "minecraft:single_block_feature": {
                "description": {"identifier": "example:denied"},
                "places_block": "minecraft:hay_block",
                "may_replace": ["minecraft:air", "minecraft:grass_block", "minecraft:snow_layer",
                                 "minecraft:coal_block", "minecraft:sea_lantern"],
                "may_not_attach_to": {"bottom": ["minecraft:redstone_block"]}
            }
        })";
        writeRule(pack, "denied", "denied", "final_pass", 0, "query.heightmap(variable.worldx, variable.worldz)");
        std::ofstream(pack / "features" / "enforced.json") << R"({
            "format_version": "1.21.40",
            "minecraft:single_block_feature": {
                "description": {"identifier": "example:enforced"},
                "places_block": "minecraft:lime_wool",
                "may_replace": ["minecraft:air"],
                "enforce_placement_rules": true,
                "enforce_survivability_rules": true
            }
        })";
        writeRule(pack, "enforced", "enforced", "final_pass", 11, "query.heightmap(variable.worldx, variable.worldz)");

        // fancy_trunk with its fancy_canopy
        std::ofstream(pack / "features" / "fancy.json") << R"({
            "format_version": "1.13.0",
            "minecraft:tree_feature": {
                "description": {"identifier": "example:fancy"},
                "may_grow_on": ["minecraft:grass_block", "minecraft:dirt", "minecraft:podzol", "minecraft:stone",
                                 "minecraft:sand", "minecraft:gravel"],
                "may_replace": ["minecraft:air", "minecraft:sea_lantern", "minecraft:coal_block"],
                "fancy_trunk": {
                    "trunk_height": {"base": 4, "variance": 2, "scale": 1.0},
                    "trunk_width": 1,
                    "trunk_block": "minecraft:bone_block",
                    "branches": {"slope": 0.5, "density": 0.5, "min_altitude_factor": 0.0},
                    "width_scale": 1.0,
                    "foliage_altitude_factor": 0.0
                },
                "fancy_canopy": {"height": 3, "radius": 2, "leaf_block": "minecraft:slime_block"}
            }
        })";
        std::ofstream(pack / "feature_rules" / "fancy.json") << R"json({
            "format_version": "1.21.20",
            "minecraft:feature_rules": {
                "description": {"identifier": "example:fancy", "places_feature": "example:fancy"},
                "conditions": {"placement_pass": "after_surface_pass",
                    "minecraft:biome_filter": {"test": "has_biome_tag", "value": "example_features"}},
                "distribution": {"iterations": 1, "z": 13, "x": 2,
                    "y": "query.heightmap(variable.worldx, variable.worldz)"}
            }
        })json";

        // the plain trunk with a spruce_canopy
        std::ofstream(pack / "features" / "spruce.json") << R"({
            "format_version": "1.13.0",
            "minecraft:tree_feature": {
                "description": {"identifier": "example:spruce"},
                "may_grow_on": ["minecraft:grass_block", "minecraft:dirt", "minecraft:podzol", "minecraft:stone",
                                 "minecraft:sand", "minecraft:gravel"],
                "may_replace": ["minecraft:air", "minecraft:sea_lantern", "minecraft:coal_block"],
                "trunk": {"trunk_height": {"range_min": 4, "range_max": 6}, "trunk_block": "minecraft:end_stone"},
                "spruce_canopy": {
                    "lower_offset": {"range_min": 1, "range_max": 3},
                    "upper_offset": {"range_min": 0, "range_max": 3},
                    "max_radius": {"range_min": 2, "range_max": 4},
                    "leaf_block": "minecraft:shroomlight"
                }
            }
        })";
        std::ofstream(pack / "feature_rules" / "spruce.json") << R"json({
            "format_version": "1.21.20",
            "minecraft:feature_rules": {
                "description": {"identifier": "example:spruce", "places_feature": "example:spruce"},
                "conditions": {"placement_pass": "after_surface_pass",
                    "minecraft:biome_filter": {"test": "has_biome_tag", "value": "example_features"}},
                "distribution": {"iterations": 1, "z": 2, "x": 15,
                    "y": "query.heightmap(variable.worldx, variable.worldz)"}
            }
        })json";

        // an ore feature replacing the underground stone
        std::ofstream(pack / "features" / "vein.json") << R"({
            "format_version": "1.21.20",
            "minecraft:ore_feature": {
                "description": {"identifier": "example:vein"},
                "count": 16,
                "discard_chance_on_air_exposure": 0,
                "replace_rules": [{"places_block": "minecraft:copper_block",
                                    "may_replace": ["minecraft:stone"]}]
            }
        })";
        writeRule(pack, "vein", "vein", "before_sky_pass", 10, "16");

        // a structure template on the surface, its marker served from structures/
        std::ofstream(pack / "features" / "templ.json") << R"({
            "format_version": "1.21.20",
            "minecraft:structure_template_feature": {
                "description": {"identifier": "example:templ"},
                "structure_name": "example:marker",
                "adjustment_radius": 4,
                "facing_direction": "north",
                "constraints": {"grounded": {}, "unburied": {}}
            }
        })";
        writeRule(pack, "templ", "templ", "final_pass", 6,
                  "query.heightmap(variable.worldx, variable.worldz)");
        std::filesystem::create_directories(pack / "structures" / "example");
        McStructure marker(Vector3i(1, 1, 1));
        const BlockState amethyst("minecraft:target");
        marker.setBlock(Vector3i(0, 0, 0), &amethyst);
        std::ofstream(pack / "structures" / "example" / "marker.mcstructure", std::ios::binary)
                << marker.serialize();

        // a search scanning +x until the child finds a cell it may place in
        std::ofstream(pack / "features" / "seek.json") << R"({
            "format_version": "1.21.20",
            "minecraft:single_block_feature": {
                "description": {"identifier": "example:seek"},
                "places_block": "minecraft:lapis_block",
                "may_replace": ["minecraft:air"]
            }
        })";
        std::ofstream(pack / "features" / "search.json") << R"({
            "format_version": "1.21.20",
            "minecraft:search_feature": {
                "description": {"identifier": "example:search"},
                "places_feature": "example:seek",
                "search_axis": "+x",
                "search_volume": {"min": [-3, -1, -3], "max": [3, 1, 3]},
                "required_successes": 1
            }
        })";
        writeRule(pack, "search", "search", "final_pass", 0,
                  "query.heightmap(variable.worldx, variable.worldz)");
    }

    LevelChunk generate(const std::unique_ptr<ChunkGenerator> &generator, uint64_t seed, int32_t x, int32_t z) {
        TerrainCache terrain(*generator);
        GeneratorChunkSource source(seed, DimensionType::Overworld, terrain);
        std::vector<Tag> blockActors;
        std::vector<Tag> entities;
        return source.generate(x, z, blockActors, entities);
    }
}

int main() {
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-feature-tests-" + std::to_string(
                                      std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        BiomeChunkGenDataRegistry::initialize();
        const auto packs = directory / "behavior_packs";
        const auto pack = packs / "features";
        std::filesystem::create_directories(pack);
        writeFeaturePack(pack);

        BehaviorPackManager manager;
        manager.discover(packs.string());
        require(manager.getPackCount() == 1, "the feature pack was not discovered");
        BiomeChunkGenDataRegistry::loadPacks(manager.getPacks());
        OverworldRulePlacer::loadPacks(manager.getPacks());

        constexpr uint64_t SEED = 1;
        const auto generator = DimensionFactory::createGenerator(DimensionType::Overworld, SEED);
        const LevelChunk chunk = generate(generator, SEED, 5, 10);

        require(chunkContains(chunk, "minecraft:quartz_pillar"), "the pack tree did not place its trunk");
        require(chunkContains(chunk, "minecraft:sea_lantern"), "the pack tree did not place its canopy");
        require(chunkContains(chunk, "minecraft:iron_block"), "the vegetation patch did not lay its ground");
        require(chunkContains(chunk, "minecraft:coal_block"), "the vegetation patch did not place its vegetation");
        require(chunkContains(chunk, "minecraft:bricks"), "the growing plant did not place its head");
        require(chunkContains(chunk, "minecraft:obsidian"), "the geode did not place its outer layer");
        require(chunkContains(chunk, "minecraft:emerald_block"), "the geode did not place its middle layer");
        require(chunkContains(chunk, "minecraft:diamond_block"), "the geode did not place its inner layer");
        require(chunkContains(chunk, "minecraft:glow_lichen"), "the multiface did not grow in the geode cavity");
        require(chunkContains(chunk, "minecraft:crafting_table"), "the attached single block was not placed");
        require(chunkContains(chunk, "minecraft:diamond_ore") || chunkContains(chunk, "minecraft:gold_ore"),
                "the weighted random picked neither ore");
        require(chunkContains(chunk, "minecraft:melon"), "the conditional list did not place its first entry");
        require(!chunkContains(chunk, "minecraft:purple_wool") && chunkContains(chunk, "minecraft:purpur_block")
                        && !chunkContains(chunk, "minecraft:pink_wool"),
                "condition_success did not end on the first condition that passed");
        require(!chunkContains(chunk, "minecraft:cyan_wool"), "a block with no side to attach to was placed");
        require(!chunkContains(chunk, "minecraft:netherite_block"), "a patch growing on itself was not dropped");
        require(chunkContains(chunk, "minecraft:red_wool") && chunkContains(chunk, "minecraft:large_amethyst_bud"),
                "the geode did not place its inner blocks");
        require(chunkContains(chunk, "minecraft:glowstone"), "the block column did not place its tip");
        require(chunkContains(chunk, "minecraft:hay_block"), "the denylisted single block was not placed");
        require(!chunkContains(chunk, "minecraft:lime_wool"),
                "the enforce_placement_rules feature was not dropped");
        require(chunkContains(chunk, "minecraft:bone_block"), "the fancy tree did not place its trunk");
        require(chunkContains(chunk, "minecraft:slime_block"), "the fancy tree did not place its canopy");
        require(chunkContains(chunk, "minecraft:end_stone"), "the spruce canopy tree did not place its trunk");
        require(chunkContains(chunk, "minecraft:shroomlight"), "the spruce canopy tree did not place its leaves");
        require(chunkContains(chunk, "minecraft:copper_block"), "the ore feature did not replace the stone");
        require(chunkContains(chunk, "minecraft:target"), "the structure template did not place its marker");
        require(chunkContains(chunk, "minecraft:lapis_block"), "the search feature did not place its child");

        const LevelChunk again = generate(generator, SEED, 5, 10);
        bool same = true;
        for (int32_t x = 0; x < 16 && same; ++x) {
            for (int32_t z = 0; z < 16 && same; ++z) {
                for (int32_t y = LevelChunk::MIN_Y; y <= LevelChunk::MAX_Y; ++y) {
                    if (chunk.getBlock(x, y, z) != again.getBlock(x, y, z)) {
                        same = false;
                        break;
                    }
                }
            }
        }
        require(same, "two generations of the same seed did not produce the same blocks");
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    return result;
}
