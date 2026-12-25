// Tests of the heating app's pure logic (tempco_probe/tempco_home.cpp), on a PC:
//   g++ -std=c++17 -Wall -Wextra -Werror -I components tests/test_home.cpp
//       components/tempco_probe/tempco_home.cpp -o build/test_home
//   build/test_home

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "protocole/tempco_home.h"

using namespace lvi;

static const uint8_t AUTRE_SERIE = 0xfe;  // hors des pièces : jamais décalée par une suppression

static int g_failed = 0, g_checks = 0;

// Fichier d'historique en mémoire, pour FlashHistory.
struct Mem : HistoryDevice {
    std::vector<uint8_t> d;
    int ecritures{0};
    bool refuse{false};  // écriture refusée (partition pleine)
    bool read(size_t o, void* p, size_t n) override {
        if (o + n > d.size()) return false;
        memcpy(p, d.data() + o, n);
        return true;
    }
    bool write(size_t o, const void* p, size_t n) override {
        if (refuse) return false;
        ecritures++;
        if (o + n > d.size()) d.resize(o + n);
        memcpy(d.data() + o, p, n);
        return true;
    }
};

#define CHECK(cond, ...)                                           \
    do {                                                           \
        g_checks++;                                                \
        if (!(cond)) {                                             \
            g_failed++;                                            \
            printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__);                                   \
            printf("\n");                                          \
        }                                                          \
    } while (0)

int main() {
    // JSON
    CHECK(json_str("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000a\"", "%s", json_str("a\"b\\c\n").c_str());
    CHECK(json_str("Épok °C") == "\"Épok °C\"", "utf-8 kept");
    CHECK(json_num1(20.44f) == "20.4" && json_num1(NAN) == "null", "num");

    // Frame ring
    FrameRing ring(3);
    bool lost = true;
    CHECK(ring.since(0, 10, lost).empty() && !lost, "empty ring");
    for (int i = 0; i < 5; i++) ring.push(std::vector<uint8_t>{0x03, (uint8_t)i, 0xaa, 0xbb}, 1000 + i, -60.4f, 12.34f);
    CHECK(ring.size() == 3 && ring.last_seq() == 5, "ring size %u last %u", (unsigned)ring.size(),
          (unsigned)ring.last_seq());
    auto all = ring.since(0, 10, lost);
    CHECK(all.size() == 3 && all[0]->seq == 3 && all[2]->seq == 5 && !lost, "since 0");
    CHECK(all[0]->rssi == -60 && all[0]->foff_10hz == 1234 && all[0]->len == 4 && all[0]->data[1] == 2, "stored");
    auto part = ring.since(1, 10, lost);
    CHECK(part.size() == 3 && lost, "lost frames 2 reported");
    part = ring.since(4, 10, lost);
    CHECK(part.size() == 1 && part[0]->seq == 5 && !lost, "since 4");
    CHECK(ring.since(0, 2, lost).size() == 2, "max");
    std::vector<uint8_t> big(100, 0x11);
    ring.push(big, 1, -50, 0);
    CHECK(ring.since(5, 10, lost)[0]->len == 64, "truncated to 64");

    // Names (UTF-8 kept whole)
    char nm[NAME_LEN];
    copy_name(nm, "Télécommande de la chambre parentale");
    CHECK(strlen(nm) <= NAME_LEN - 1 && std::string(nm).find("Télécommande") == 0, "%s", nm);
    copy_name(nm, "aaaaaaaaaaaaaaaaaaaaaaé");  // 22 a + é (2 bytes) = 24 bytes: é dropped whole
    CHECK(strlen(nm) == 22, "utf-8 not cut: %u", (unsigned)strlen(nm));

    // Rooms
    RoomsStore rooms;
    CHECK(set_room(rooms, -1, "Salon", 1500, 0xf11a6571, 0xf14f8b6c) && rooms.n == 1, "room added");
    CHECK(set_room(rooms, -1, "Cuisine", 1000, 0xf1000002, 0) && rooms.n == 2, "room 2");
    CHECK(set_room(rooms, 0, "Séjour", 1250, 0xf11a6571, 0xf14f8b6c) && rooms.rooms[0].watts == 1250 &&
              std::string(rooms.rooms[0].name) == "Séjour",
          "room edited");
    CHECK(!set_room(rooms, 5, "x", 1, 0, 0), "bad index");
    CHECK(remove_room(rooms, 0) && rooms.n == 1 && std::string(rooms.rooms[0].name) == "Cuisine", "room removed");

    // History
    Mem hmem;
    FlashHistory h(5);
    bool hneuf = false;
    h.open(&hmem, hneuf);
    for (uint32_t m = 0; m < 4; m++) {
        h.add(Sample{m * 10, 0, 0, (uint8_t)(m % 2 ? 100 : 0), (int16_t)(190 + m), 200});
        h.add(Sample{m * 10, 1, 3, 0xff, NO_TEMP, 170});
    }
    h.flush();
    CHECK(h.size() == 5, "history capped");
    auto r0 = h.query(0, 0);
    CHECK(r0.size() == 2 && r0[0].minute == 20 && r0[1].minute == 30, "room 0: %u", (unsigned)r0.size());
    CHECK(h.query(1, 25).size() == 1, "from minute");
    Stats st = room_stats(r0, 10, 1500);
    CHECK(st.has_temp && fabsf(st.min_c - 19.2f) < 0.01f && fabsf(st.max_c - 19.3f) < 0.01f, "min max %.2f %.2f",
          st.min_c, st.max_c);
    CHECK(fabsf(st.heat_hours - 10.0f / 60.0f) < 0.001f && fabsf(st.heat_share - 0.5f) < 0.001f, "heat %.3f %.2f",
          st.heat_hours, st.heat_share);
    CHECK(fabsf(st.kwh - 0.25f) < 0.001f, "kwh %.3f", st.kwh);
    Stats none = room_stats(h.query(1, 0), 10, 1000);
    CHECK(!none.has_temp && none.kwh == 0, "no data");
    h.drop_room(0);
    auto rest = h.query(-1, 0);
    CHECK(rest.size() == 3 && rest[0].room == 0 && rest[0].set == 170, "drop room shifts: %u", (unsigned)rest.size());

    // Alerts
    const uint32_t M = 60000;
    RoomAlert a = room_alert(true, true, 5 * M, true, 4.5f, 5.0f, 100 * M, 30 * M);
    CHECK(!a.silent && a.cold, "cold");
    a = room_alert(true, true, 31 * M, true, 4.5f, 5.0f, 100 * M, 30 * M);
    CHECK(a.silent && !a.cold, "silent, stale temperature not cold");
    a = room_alert(true, false, 0, false, 0, 5.0f, 10 * M, 30 * M);
    CHECK(!a.silent && !a.cold, "never heard, just booted");
    a = room_alert(true, false, 0, false, 0, 5.0f, 31 * M, 30 * M);
    CHECK(a.silent, "never heard after 30 min");
    a = room_alert(false, false, 0, false, 0, 5.0f, 99 * M, 30 * M);
    CHECK(!a.silent && !a.cold, "no radiator configured");

    // Temperatures per mode (remote's rules).
    {
        RoomTemps rt;
        temps_default(rt);
        CHECK(mode_temp(rt, 0, 0) == 190 && mode_temp(rt, 0, 3) == 160 && mode_temp(rt, 0, 2) == 70 &&
                  mode_temp(rt, 0, 1) == 70,
              "defaults");
        CHECK(set_mode_temp(rt, 0, 3, 195) == 185, "eco <= confort - 0.5");
        CHECK(set_mode_temp(rt, 0, 0, 250) == 250 && set_mode_temp(rt, 0, 3, 230) == 190, "eco <= 19");
        CHECK(set_mode_temp(rt, 0, 0, 170) == 170 && mode_temp(rt, 0, 3) == 165, "confort lowered: eco follows");
        CHECK(set_mode_temp(rt, 0, 2, 30) == 50 && set_mode_temp(rt, 0, 2, 120) == 100, "hors gel 5-10");
        CHECK(set_mode_temp(rt, 0, 0, 10) == 55 && set_mode_temp(rt, 0, 0, 400) == 300, "confort 5.5-30");
        CHECK(set_mode_temp(rt, 0, 0, 213) == 215 && set_mode_temp(rt, 0, 0, 212) == 210, "steps of 0.5");
        CHECK(set_mode_temp(rt, 0, 0, 55) == 55 && mode_temp(rt, 0, 3) == 50, "confort at minimum");
        CHECK(set_mode_temp(rt, 0, 8, 200) == 0 && set_mode_temp(rt, 12, 0, 200) == 0, "invalid");
    }

    // « Je suis là » / « Je suis absent » : la pièce reprend les températures de la maison.
    {
        RoomTemps rt;
        temps_default(rt);
        const int16_t def[3] = {190, 170, 50};
        set_mode_temp(rt, 2, 0, 225);
        set_mode_temp(rt, 2, 3, 180);
        set_mode_temp(rt, 2, 2, 90);
        set_mode_temp(rt, 3, 0, 225);
        align_room_temps(rt, 2, def, 300);
        CHECK(mode_temp(rt, 2, 0) == 190 && mode_temp(rt, 2, 3) == 170 && mode_temp(rt, 2, 2) == 50, "pièce alignée");
        CHECK(mode_temp(rt, 3, 0) == 225, "les autres pièces ne changent pas");
        align_room_temps(rt, 2, def, 160);
        CHECK(mode_temp(rt, 2, 0) == 160 && mode_temp(rt, 2, 3) == 155, "alignée dans la limite de son maximum");
        set_mode_temp(rt, 2, 0, 100);
        align_room_temps(rt, 2, def, 300);
        CHECK(mode_temp(rt, 2, 0) == 190 && mode_temp(rt, 2, 3) == 170, "éco remonte avec le confort");
    }

    // Maximum temperature and power limit (advanced settings of the remote).
    {
        RoomTemps rt;
        temps_default(rt);
        RoomOpts o;
        set_mode_temp(rt, 1, 0, 240);
        CHECK(set_max_temp(rt, o, 1, 220) == 220 && mode_temp(rt, 1, 0) == 220, "max caps confort");
        CHECK(set_mode_temp(rt, 1, 0, 250, o.max_c10) == 220, "confort above max refused");
        CHECK(set_max_temp(rt, o, 1, 175) == 175 && mode_temp(rt, 1, 3) == 160, "eco below max - 0.5 stays");
        CHECK(set_max_temp(rt, o, 1, 160) == 160 && mode_temp(rt, 1, 0) == 160 && mode_temp(rt, 1, 3) == 155,
              "eco follows max");
        CHECK(set_max_temp(rt, o, 1, 500) == 300 && set_max_temp(rt, o, 1, 0) == 55, "max 5.5-30");
        CHECK(power_step(55) == 55 && power_step(70) == 70 && power_step(100) == 100 && power_step(0) == 55 &&
                  power_step(80) == 70 && power_step(90) == 100,
              "power steps");
    }

    // Lost link: reports every 3 min (three frames 1 s apart), then every minute.
    {
        LinkWatch w;
        uint32_t t = 10000;
        for (int k = 0; k < 5; k++, t += 180000)
            for (int f = 0; f < 3; f++) w.report(t + f * 1000, false);
        CHECK(!w.lost(), "3-min reports: link ok");
        w.report(t, true);  // answers to the module don't count
        w.report(t + 30000, true);
        CHECK(!w.lost(), "answers ignored");
        t += 60000;
        for (int k = 0; k < 3; k++, t += 60000) w.report(t, false);
        CHECK(w.lost(), "1-min reports: link lost");
        t += 120000;
        w.report(t, false);
        CHECK(!w.lost(), "back to 3 min: link ok");
    }

    {
        FrameRing off(4);
        off.set_capacity(0);
        off.push({1, 2, 3}, 10, -50, 0);
        bool lost = false;
        CHECK(off.capacity() == 0 && off.size() == 0 && off.since(0, 10, lost).empty(), "listening window off");
        off.set_capacity(3);
        off.push({1, 2}, 11, -50, 0);
        CHECK(off.size() == 1 && off.since(0, 10, lost).size() == 1, "listening window back on");
    }
    {
        // History in a file: across a restart and a wrap-around.
        Mem mem;
        FlashHistory h(10);
        bool fresh = false;
        CHECK(h.open(&mem, fresh) && fresh && h.size() == 0, "history file started");
        for (uint32_t m = 1; m <= 14; m++) {
            Sample s;
            s.minute = m;
            s.room = (uint8_t)(m % 3 == 0 ? AUTRE_SERIE : m % 2);
            s.temp = (int16_t)(200 + m);
            h.add(s);
            if (m == 6) h.flush();
        }
        CHECK(h.pending() == 8 && h.size() == 14, "pending %u size %u", (unsigned)h.pending(), (unsigned)h.size());
        h.flush();
        FlashHistory back(10);
        CHECK(back.open(&mem, fresh) && !fresh && back.size() == 10, "history file reopened %u", (unsigned)back.size());
        auto all = back.query(-1, 0);
        CHECK(all.size() == 10 && all.front().minute == 5 && all.back().minute == 14 && all.back().temp == 214,
              "oldest dropped after the wrap");
        CHECK(back.query(1, 0).size() == 4 && back.query(AUTRE_SERIE, 0).size() == 3 && back.query(-1, 12).size() == 3,
              "filters by room and time");
        Sample p;
        p.minute = 15;
        p.room = 1;
        back.add(p);
        back.drop_room(0);
        auto d = back.query(-1, 0);
        bool none0 = true;
        for (auto& s : d) none0 &= s.room == 0 || s.room == AUTRE_SERIE;
        CHECK(d.size() == 8 && back.query(0, 0).size() == 5 && back.query(AUTRE_SERIE, 0).size() == 3 && none0,
              "room dropped, higher rooms shifted, outdoor kept (%u)", (unsigned)d.size());
    }
    {
        // Écriture par blocs, avec passage par la fin du fichier, et lecture de toutes les pièces en une fois.
        Mem mem;
        FlashHistory h(100);
        bool fresh = false;
        h.open(&mem, fresh);
        for (uint32_t m = 1; m <= 150; m++) {
            Sample s;
            s.minute = m;
            s.room = (uint8_t)(m % 5);
            h.add(s);
            if (m == 60 || m == 90) h.flush();
        }
        mem.ecritures = 0;
        CHECK(h.pending() == 60 && h.flush() && mem.ecritures == 4, "60 samples in 3 pieces and the header: %d",
              mem.ecritures);
        FlashHistory back(100);
        CHECK(back.open(&mem, fresh) && !fresh && back.size() == 100, "reopened after the wrap");
        auto all = back.query(-1, 0);
        bool suite = all.size() == 100;
        for (size_t k = 0; suite && k < all.size(); k++) suite = all[k].minute == 51 + k;
        CHECK(suite, "all samples in order after the wrap");
        auto parPiece = back.query_rooms(4, 60);  // room 4 left out
        bool pareil = parPiece.size() == 4;
        for (int r = 0; pareil && r < 4; r++) {
            auto une = back.query(r, 60);
            pareil = !une.empty() && une.size() == parPiece[r].size();
            for (size_t k = 0; pareil && k < une.size(); k++) pareil = une[k].minute == parPiece[r][k].minute;
        }
        CHECK(pareil, "one pass gives the same as one query per room");
    }
    {
        // Écriture refusée : rien n'avance, la file reste petite, et tout repart quand l'écriture revient.
        Mem mem;
        FlashHistory h(500);
        bool fresh = false;
        h.open(&mem, fresh);
        Sample s;
        s.minute = 1;
        h.add(s);
        CHECK(h.flush(), "first write");
        mem.refuse = true;
        for (uint32_t m = 2; m <= 1000; m++) {
            s.minute = m;
            h.add(s);
        }
        CHECK(!h.flush() && h.pending() == FlashHistory::MAX_PENDING, "pending capped while writing fails: %u",
              (unsigned)h.pending());
        mem.refuse = false;
        FlashHistory back(500);
        CHECK(back.open(&mem, fresh) && !fresh && back.size() == 1, "file unchanged by the failed writes: %u",
              (unsigned)back.size());
        CHECK(h.flush() && h.pending() == 0, "written again once possible");
        FlashHistory again(500);
        auto all = again.open(&mem, fresh) ? again.query(-1, 0) : std::vector<Sample>{};
        CHECK(all.size() == 1 + FlashHistory::MAX_PENDING && all.front().minute == 1 && all.back().minute == 1000 &&
                  all[1].minute == 1000 - FlashHistory::MAX_PENDING + 1,
              "no duplicates, newest kept: %u", (unsigned)all.size());
    }

    {
        // Programme de la maison : fenêtre du jour, passage de minuit, absence, heure inconnue.
        CHECK(house_mode_at(1, 480, 1320, 510, 1380, 479, false) == 0x03 &&
                  house_mode_at(1, 480, 1320, 510, 1380, 480, false) == 0x00 &&
                  house_mode_at(1, 480, 1320, 510, 1380, 1319, false) == 0x00 &&
                  house_mode_at(1, 480, 1320, 510, 1380, 1320, false) == 0x03 &&
                  house_mode_at(1, 480, 1320, 510, 1380, 500, true) == 0x03 &&
                  house_mode_at(1, 480, 1320, 510, 1380, 1350, true) == 0x00,
              "je suis là : confort de 8 h à 22 h");
        CHECK(house_mode_at(1, 1320, 360, 1320, 360, 1400, false) == 0x00 &&
                  house_mode_at(1, 1320, 360, 1320, 360, 200, false) == 0x00 &&
                  house_mode_at(1, 1320, 360, 1320, 360, 600, false) == 0x03,
              "fenêtre à cheval sur minuit");
        CHECK(house_mode_at(2, 480, 1320, 0, 0, -1, false) == 0x02 &&
                  house_mode_at(3, 480, 1320, 0, 0, -1, false) == 0x01 &&
                  house_mode_at(1, 480, 1320, 0, 0, -1, false) == 0xff &&
                  house_mode_at(0, 480, 1320, 0, 0, 600, false) == 0xff,
              "hors gel, arrêt, heure inconnue, sans programme");
        // Énergie : 1 h à 1500 W = 1500 Wh ; limite 55 % comptée seulement avec l'option.
        uint8_t p55 = 0;
        for (uint8_t k = 0; k < 255 && power_step(k) != 55; k++) p55 = (uint8_t)(k + 1);
        CHECK(energy_wh(3600, 1500, 0, 0) == 1500.0 && energy_wh(3600, 1500, CAP_POWER, p55) == 1500.0 &&
                  energy_wh(3600, 1500, CAP_POWER | CAP_ENERGY_LIMIT, p55) > 824.9 &&
                  energy_wh(3600, 1500, CAP_POWER | CAP_ENERGY_LIMIT, p55) < 825.1,
              "énergie et limite de puissance");
    }

    {
        // De 5 à 19 °C à 0,5 °C/h : 28 h, bornées à 48 h ; déjà chaude : à l'heure d'arrivée ; inconnue : 48 h.
        uint32_t arr = 1000000;
        CHECK(preheat_start(arr, 5.0f, 19.0f, 0.5f, 48) == arr - 28 * 3600 &&
                  preheat_start(arr, 5.0f, 19.0f, 0.2f, 48) == arr - 48 * 3600 &&
                  preheat_start(arr, 20.0f, 19.0f, 0.5f, 48) == arr &&
                  preheat_start(arr, NAN, 19.0f, 0.5f, 48) == arr - 48 * 3600,
              "départ de la relance");
        CHECK(learn_rate(0.5f, 1.5f) == 1.0f && learn_rate(0.5f, 20.0f) == 5.0f && learn_rate(0, 0.01f) == 0.1f,
              "vitesse apprise");
        WindowWatch w;
        bool t1 = w.feed(0, 200), t2 = w.feed(180000, 196), t3 = w.feed(360000, 189);
        WindowWatch w2;
        bool u1 = w2.feed(0, 200), u2 = w2.feed(700000, 185);
        CHECK(!t1 && !t2 && t3 && !u1 && !u2, "fenêtre : 1,1 °C en 6 min oui, en 11 min non");
        uint16_t d1 = day_id(2026, 12, 15), d2 = day_id(2027, 1, 1);
        CHECK(day_id(2020, 1, 1) == 0 && day_id(2020, 3, 1) == 60 && d2 - d1 == 17 && month_id(2026, 12) == 83,
              "identifiants de jours");
        static EnergyLog e;
        e.add(0, 100, d1, month_id(2026, 12));
        e.add(0, 50, d1, month_id(2026, 12));
        e.add(1, 20, d1 + 1, month_id(2026, 12));
        e.add(0, 10, d1 + 35, month_id(2027, 1));  // même case que d1, 35 jours plus tard
        CHECK(e.day(1, d1 + 1) == 20 && e.day(0, d1) == 0 && e.day(0, d1 + 35) == 10 &&
                  e.month(0, month_id(2026, 12)) == 150,
              "énergie par jour et par mois");
        e.drop_room(0);
        CHECK(e.day(0, d1 + 1) == 20 && e.month(0, month_id(2026, 12)) == 20, "énergie : pièce supprimée");
        float v[4] = {1, 2, 3, 4};
        drop_slot(v, 1, 0.5f);
        CHECK(v[0] == 1 && v[1] == 3 && v[2] == 4 && v[3] == 0.5f, "valeurs par pièce : pièce du milieu supprimée");
        drop_slot(v, 3, 9.0f);
        drop_slot(v, 4, 0.0f);
        CHECK(v[2] == 4 && v[3] == 9, "valeurs par pièce : dernière place, puis hors limites");
    }

    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
