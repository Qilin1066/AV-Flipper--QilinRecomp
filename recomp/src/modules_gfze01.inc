// GFZE01's relocatable modules (rel.hpp, RelModule): each file's path, module ID, SHA-256 and size
// on the disc, and the lifter's placement. Printed by `qilin modules <disc>`.
constexpr RelModule kGfze01Modules[] = {
    {"fze.car_colchg.rel", 9, "4d8e351c06b111a6992affe48bf16101a6575d4f800efd2175f333b8afc31ff6", 12804, 0x81900000u, 0x82800000u},
    {"fze.customize.rel", 3, "98baeab7399af798ebdbb80b501d3b234c7dad193a879af0280bdeaf0db8bb05", 277996, 0x81902200u, 0x82800100u},
    {"fze.interview.rel", 17, "ba32d6b6289e2d940beced607a4c2b9cedd7470a0d9dfb2a43c85c4ff106301e", 471336, 0x81934600u, 0x828A2600u},
    {"fze.movie.rel", 5, "28a505ba23e61ae6f07e60e9f51a4ee3d999c3fedef2673b498712bfa819731e", 30560, 0x819A2600u, 0x828A2A00u},
    {"fze.movie_module.rel", 12, "2e6497b3f51d681f37cbe28ba55a272756b8ef370ba2d31071d0f99d00486850", 298552, 0x819A8000u, 0x828A3600u},
    {"fze.option.rel", 4, "8ba90d86106783ebf7ea8527b93a3b56ee8719fc376a6c492d068305e432f7a7", 101272, 0x819EAB00u, 0x828C1A00u},
    {"fze.pilotpoint.rel", 14, "14c40c0b7584abe760c1cc79a07917d702c96a89ce4f7c25e3d54820bff81e3d", 95260, 0x819FC200u, 0x828C7100u},
    {"fze.profile.rel", 16, "e2ff47036f67a9b07f1da096b3ea659ecebc62fd60d674dfe91a22a33cacfee4", 579524, 0x81A0DE00u, 0x828D0600u},
    {"fze.replay.rel", 13, "c2afa1bfc159ce82d02b92afe13369e10b98756a87490673813a3abac671b321", 6688, 0x81A98400u, 0x82956700u},
    {"fze.sample.rel", 18, "f0f308b5714888b0b9b2c05c9c1f2bec8e3f25c45bdc4a4bb7f375b0c1bcc0fe", 2232, 0x81A99600u, 0x82956800u},
    {"fze.sel.rel", 10, "3e8e1cfffffb144cbf0459037922f9e33a9370faf36da0b39d24e0ddd67fe68a", 261536, 0x81A99E00u, 0x82956800u},
    {"fze.story.rel", 7, "6daf433ffd809fccfc12bf4dd95fffa720936b135f80429e8c4e25cde336bb3b", 124108, 0x81AC9300u, 0x829AC500u},
    {"fze.title.rel", 8, "ef0d93bbe38d83d7dcf328da1326c5f3e43bb89b9cc35225c5e526c1210d1851", 150912, 0x81AE4300u, 0x829AE000u},
    {"fze.winning.rel", 15, "bcd7e463f15c7ab1d006887ad85ff4cc5b99ddc22e1c511dfcca456e6d5ff7e4", 41176, 0x81AFF500u, 0x829AE600u},
    // Not a REL on the disc: the hash and the size are of the module its loader, named last, makes of it.
    {"enemy_line/line__.bin", 1, "5def1991aef63c075dff41de006194185fc4a5fdd9032dd379d900010f42b405", 2221812, 0x81B07000u, 0x829AEB00u, "fze.sample.rel"},
};
