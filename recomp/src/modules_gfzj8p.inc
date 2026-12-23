// GFZJ8P's relocatable modules (rel.hpp, RelModule): each file's path, module ID, SHA-256 and size
// on the disc, and the lifter's placement. Printed by `qilin modules <disc>`.
constexpr RelModule kGfzj8pModules[] = {
    {"fz.car_colchg.rel", 7, "43c007739d94649313d687e148ef1b96287b8a6e277f71e2fb8053654fed1335", 15852, 0x81900000u, 0x82800000u},
    {"fz.customize.rel", 1, "12713bca253c85125202adcedd52d33e41c136c9c013560a6bf1e7b2a751ecdf", 301692, 0x81902800u, 0x82800100u},
    {"fz.ext_func_module.rel", 8, "dcc1be37a5eddbcae8909bab5c772e554f825595446958532ccba3fae99c8e82", 57464, 0x81933400u, 0x82970900u},
    {"fz.interview.rel", 4, "405d29fc0f17b76200a747eb427dc7a10c87b25f14f72d6d96d0cfa16ef8faa6", 445088, 0x81940D00u, 0x82971500u},
    {"fz.movie.rel", 12, "4cdd86567ca063fd84b05feaaadc0f58773ef1792022e7609785793c105c02b2", 30376, 0x819A7A00u, 0x82971700u},
    // Not fz.operation.rel (module 4 too): it was linked against another build of main.dol (nearly
    // all its calls into it land inside functions). The runtime stops if the game ever links it.
    {"fz.option.rel", 11, "2e670c59ec237470191a60d7ea8be58a8ab26b440220ef198610c2e049a1263f", 38304, 0x819AE900u, 0x82971F00u},
    {"fz.pilotpoint.rel", 2, "966789ca5dec1cdb0561128040fb46fe8ac385052a5c701420995614445c7b0c", 145812, 0x819B4300u, 0x82972200u},
    {"fz.replay.rel", 3, "e59477f17d584844881bafecb45d05be77252812abf98f44073aea692148affd", 6168, 0x819CAA00u, 0x8297B700u},
    {"fz.sel.rel", 14, "bfd000f66134d2e80bfde98fdec0bae781442ca008aff552705b9296c08a6159", 325596, 0x819CB900u, 0x8297B800u},
    {"fz.story.rel", 9, "53b0d9716de7fc61a6891267c2120bf0b194be9f135f7a724918a8421d7763ef", 99080, 0x819FFE00u, 0x829CEB00u},
    {"fz.test.rel", 13, "fde7c52347275aae6dd10b8a63cdee19910542a1e1aa267fb46fee181a278c82", 177500, 0x81A14200u, 0x829CEF00u},
    {"fz.testmode.rel", 6, "60ca9f01bfa184a26e037c0a029ea57663e6d8d9f1180f5acfdabad127f5765b", 39836, 0x81A30C00u, 0x82A04300u},
    {"fz.title.rel", 15, "dc850b75f749ebe60be48511368c7d49c2e060ab8789177d5e95c1ae16148aca", 145076, 0x81A37600u, 0x82A16400u},
    {"fz.window.rel", 10, "79e7a81d4477275038d0576fe751d048a701c82a869d3bf92b3ad7384bdc5e3b", 62572, 0x81A4D600u, 0x82A16B00u},
    {"fz.winning.rel", 5, "767b94f89a03a5194bdd1f6f857d2cf2262885a41315c2588c313de40bdb3b70", 30836, 0x81A58500u, 0x82A47900u},
};
