// GMBE8P's relocatable modules (rel.hpp, RelModule): each file's path, module ID, SHA-256 and size
// on the disc, and the lifter's placement. Printed by `qilin modules <disc>`.
constexpr RelModule kGmbe8pModules[] = {
    {"test/mkbe.option.rel", 11, "cbad2905fbc272e5d7b82ee10d5dcbc3bd38185cca29f8e6413cb2abee1d6e8c", 79576, 0x81900000u, 0x82800000u},
    {"test/mkbe.rel_mini_billiards.rel", 8, "69bce8202df9c52aacd37c4b35b8e6e883c3640a4c1caf1806a06d1b684ff701", 165853, 0x8190E300u, 0x82807000u},
    {"test/mkbe.rel_mini_bowling.rel", 4, "158a694e82d021bfdf82bf2a9cf08afa0e071b13d73d7c882d3a7362d692f40a", 102680, 0x8192F900u, 0x82812500u},
    {"test/mkbe.rel_mini_fight.rel", 5, "c1e440ef8a9d360a45a373171c3c60ca815b5273255674b9a25dc72c7614db0b", 153137, 0x81944E00u, 0x8282D800u},
    {"test/mkbe.rel_mini_golf.rel", 7, "ce8e7aa550cf0a4f0f8f54c1bef23f0d1dbb4f64bdfed380d9f4a4ece39edac4", 214984, 0x81962B00u, 0x82846E00u},
    {"test/mkbe.rel_mini_pilot.rel", 6, "80ddb59a8587eefa5d2bc4bb8c622547b30cec88328fe8d281826299d7908822", 72960, 0x8198D500u, 0x82847100u},
    {"test/mkbe.rel_mini_race.rel", 3, "dec6e0b09d4a7e96d140b9c127b3d0e906ca86f7232e271c55f417b28c8a8eb3", 109862, 0x8199A900u, 0x82847200u},
    {"test/mkbe.rel_sample.rel", 9, "f82266bdd02601e18d0dfb88d1d0641e92f2dc5afc7684c2ebc150678e25bdec", 1044, 0x819B0900u, 0x82848E00u},
    {"test/mkbe.sel_ngc.rel", 1, "8bb496717977a1505cd88c02157bb0fb17b4dc76f12f64fb086e5fad0793d2b7", 126497, 0x819B0D00u, 0x82848F00u},
    {"test/mkbe.sel_stage.rel", 2, "e415c5a1a6abfdeab19d2b02f311a2ea18898df858712a11d8418348b415fc76", 6237, 0x819C8200u, 0x82849A00u},
    {"test/mkbe.test_mode.rel", 10, "c8d1131644976e7fcd8890a88a7a7e82f1cf4558206cd8ca79502b2b8903bcd2", 125981, 0x819C9200u, 0x82849B00u},
};
