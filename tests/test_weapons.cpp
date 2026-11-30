#include <vector>
#include "doctest/doctest.h"
#include "tt/grid.h"
#include "tt/weapons.h"

using namespace tt;

struct Fired {
    uint32_t age;
    int angle;
    Shot shot;
};

static std::vector<Fired> Run(WeaponState weapon, uint32_t ticks) {
    std::vector<Fired> fired;
    for (uint32_t i = 0; i < ticks; i++) {
        const uint32_t age = weapon.age;
        Shot shot;
        if (StepWeapon(weapon, &shot)) fired.push_back({age, weapon.angle_deg, shot});
    }
    return fired;
}

TEST_CASE("cannon fires on placement and then every 0.5 s, straight at the enemy") {
    const auto fired = Run(MakeWeapon(1, WeaponType::Cannon, Side::White, 6, 12, 0), 100);
    REQUIRE(fired.size() == 4);
    CHECK(fired[0].age == 0);
    CHECK(fired[1].age == 30);
    CHECK(fired[2].age == 60);
    CHECK(fired[3].age == 90);
    CHECK(fired[0].shot.pos.x == 260);
    CHECK(fired[0].shot.pos.y == 500);
    CHECK(fired[0].shot.vel.x == 0);
    CHECK(fired[0].shot.vel.y == -kCannonSpeed);

    const auto black = Run(MakeWeapon(2, WeaponType::Cannon, Side::Black, 6, 7, 0), 1);
    REQUIRE(black.size() == 1);
    CHECK(black[0].shot.vel.y == kCannonSpeed);
}

TEST_CASE("cannon animation cycles through its three frames after each shot") {
    WeaponState weapon = MakeWeapon(1, WeaponType::Cannon, Side::White, 6, 12, 0);
    std::vector<int> frames;
    for (int i = 0; i < 31; i++) {
        StepWeapon(weapon, nullptr);
        frames.push_back(weapon.anim_frame);
    }
    CHECK(frames[0] == 0);
    CHECK(frames[8] == 0);
    CHECK(frames[9] == 1);
    CHECK(frames[18] == 1);
    CHECK(frames[19] == 2);
    CHECK(frames[28] == 2);
    CHECK(frames[29] == 0);
    CHECK(frames[30] == 0);
}

TEST_CASE("scannon stays still and never fires without an enemy target") {
    auto weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    for (int tick = 0; tick < 900; ++tick) {
        CHECK_FALSE(StepWeapon(weapon, nullptr));
        CHECK(weapon.angle_deg == 0);
        CHECK(weapon.shot_age == -1);
        CHECK(weapon.anim_frame == 0);
    }
    CHECK(weapon.age == 900);
    weapon.active = true;
    CHECK(StepWeapon(weapon, nullptr));
    CHECK(weapon.shot_age == 0);
}

TEST_CASE("scannon fires three fast rounds then recovers while a target remains") {
    auto weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    weapon.active = true;
    const auto fired = Run(weapon, 220);
    const uint32_t ages[] = {0, 12, 24, 72, 84, 96, 144, 156, 168, 216};
    REQUIRE(fired.size() == 10);
    for (size_t i = 0; i < fired.size(); i++) {
        CAPTURE(i);
        CHECK(fired[i].age == ages[i]);
        CHECK(fired[i].angle == 0);
    }
}

TEST_CASE("scannon shots leave from the barrel tip, 18 px out") {
    auto weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    weapon.active = true;
    Shot shot;
    REQUIRE(StepWeapon(weapon, &shot));
    const Vec2 c = CellCenter(6, 12);
    CHECK(shot.pos.x == doctest::Approx(c.x));
    CHECK(shot.pos.y == doctest::Approx(c.y - kSCannonBarrel));
    CHECK(shot.vel.y == doctest::Approx(-kSCannonSpeed));
    weapon.aim_deg = 45;
    const auto fired = Run(weapon, 23);
    REQUIRE(fired.size() == 1);
    CHECK(fired[0].age == 23);
    const float h = 0.70710678f;
    CHECK(fired[0].shot.pos.x == doctest::Approx(c.x + kSCannonBarrel * h));
    CHECK(fired[0].shot.pos.y == doctest::Approx(c.y - kSCannonBarrel * h));
    CHECK(fired[0].shot.vel.x == doctest::Approx(kSCannonSpeed * h));
    CHECK(fired[0].shot.vel.y == doctest::Approx(-kSCannonSpeed * h));
}

TEST_CASE("scannon turns the shortest way and only fires after reaching its target") {
    for (int direction : {-1, 1}) {
        CAPTURE(direction);
        auto weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
        weapon.active = true;
        weapon.angle_deg = direction == 1 ? 350 : 10;
        weapon.aim_deg = direction == 1 ? 10 : 350;
        for (int tick = 0; tick < 9; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
        CHECK(weapon.angle_deg == (direction == 1 ? 8 : 352));
        CHECK(StepWeapon(weapon, nullptr));
        CHECK(weapon.angle_deg == weapon.aim_deg);
    }
    auto behind = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    behind.active = true;
    behind.aim_deg = 180;
    CHECK_FALSE(StepWeapon(behind, nullptr));
    CHECK(behind.angle_deg == 2);
    for (int tick = 1; tick < 89; ++tick) CHECK_FALSE(StepWeapon(behind, nullptr));
    CHECK(StepWeapon(behind, nullptr));
    CHECK(behind.angle_deg == 180);
}

TEST_CASE("scannon target loss preserves burst cooldown without firing queued rounds") {
    auto weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    weapon.active = true;
    REQUIRE(StepWeapon(weapon, nullptr)); // age 0
    weapon.active = false;
    for (int tick = 1; tick < 5; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    weapon.active = true;
    for (int tick = 5; tick < 12; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(StepWeapon(weapon, nullptr)); // age 12, second round
    for (int tick = 13; tick < 24; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(StepWeapon(weapon, nullptr)); // age 24, third round
    CHECK(weapon.cooldown == kSCannonRecovery);
    weapon.active = false;
    for (int tick = 25; tick < 72; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(weapon.cooldown == 1);
    weapon.active = true;
    CHECK(StepWeapon(weapon, nullptr)); // age 72, cooldown elapsed while idle
    weapon.active = false;
    for (int tick = 0; tick < 100; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    weapon.active = true;
    CHECK(StepWeapon(weapon, nullptr));
    for (int tick = 1; tick < 12; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(StepWeapon(weapon, nullptr));
}

TEST_CASE("scannon stops turning immediately when its target disappears") {
    auto weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    weapon.active = true;
    weapon.aim_deg = 90;
    for (int tick = 0; tick < 10; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(weapon.angle_deg == 20);
    weapon.active = false;
    for (int tick = 0; tick < 100; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(weapon.angle_deg == 20);
    CHECK(weapon.shot_age == -1);
    weapon.active = true;
    weapon.aim_deg = 0;
    for (int tick = 0; tick < 9; ++tick) CHECK_FALSE(StepWeapon(weapon, nullptr));
    CHECK(StepWeapon(weapon, nullptr));
}

TEST_CASE("black weapons are the point reflection of white ones") {
    for (WeaponType type : {WeaponType::Cannon, WeaponType::SCannon}) {
        CAPTURE((int)type);
        auto white_weapon = MakeWeapon(1, type, Side::White, 4, 13, 0);
        auto black_weapon = MakeWeapon(2, type, Side::Black, kCols - 1 - 4, kRows - 1 - 13, 0);
        white_weapon.active = black_weapon.active = true;
        white_weapon.aim_deg = black_weapon.aim_deg = 315;
        const auto white = Run(white_weapon, 500);
        const auto black = Run(black_weapon, 500);
        REQUIRE(white.size() == black.size());
        REQUIRE(!white.empty());
        for (size_t i = 0; i < white.size(); i++) {
            CHECK(black[i].age == white[i].age);
            CHECK(black[i].shot.pos.x == doctest::Approx(kBoardW - white[i].shot.pos.x));
            CHECK(black[i].shot.pos.y == doctest::Approx(kBoardH - white[i].shot.pos.y));
            CHECK(black[i].shot.vel.x == doctest::Approx(-white[i].shot.vel.x));
            CHECK(black[i].shot.vel.y == doctest::Approx(-white[i].shot.vel.y));
        }
    }
}

TEST_CASE("sprite rotation adds 180 degrees for black") {
    WeaponState weapon = MakeWeapon(1, WeaponType::SCannon, Side::White, 6, 12, 0);
    weapon.angle_deg = 45;
    CHECK(SpriteRotationDeg(weapon) == 45);
    weapon.side = Side::Black;
    CHECK(SpriteRotationDeg(weapon) == 225);
    CHECK(SpriteRotationDeg(MakeWeapon(2, WeaponType::Cannon, Side::Black, 0, 0, 0)) == 180);
}

TEST_CASE("DirFromDeg is exact on multiples of 45") {
    CHECK(DirFromDeg(-90).x == 0);
    CHECK(DirFromDeg(-90).y == -1);
    CHECK(DirFromDeg(-45).x == DirFromDeg(45).x);
    CHECK(DirFromDeg(-45).y == -DirFromDeg(45).y);
    CHECK(DirFromDeg(-135).x == -DirFromDeg(-45).x);
    CHECK(DirFromDeg(30).x == doctest::Approx(0.8660254));
}
