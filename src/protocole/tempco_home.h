#pragma once

// Pure logic of the heating app (no ESPHome dependency, tested on a PC):
// the frame buffer the "Écoute" page reads, the rooms and device names saved
// on the module, the per-room history, and JSON helpers.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lvi {

// ---------------------------------------------------------------------------
// JSON

// The string between quotes, escaped (", \, control characters).
std::string json_str(const std::string& s);
// One decimal, '.' separator; "null" for NaN.
std::string json_num1(float v);

// ---------------------------------------------------------------------------
// Frames heard, for the "Écoute" page: a fixed ring, numbered from 1.

struct StoredFrame {
    uint32_t seq{0};
    uint32_t ms{0};
    int8_t rssi{0};
    int16_t foff_10hz{0};  // frequency offset in 10 Hz steps
    uint8_t len{0};
    uint8_t data[64]{};
};

class FrameRing {
  public:
    explicit FrameRing(size_t capacity) : buf_(capacity) {}
    // Changes the size (0: the window is off, no memory used); forgets the frames.
    void set_capacity(size_t n);
    void push(const std::vector<uint8_t>& p, uint32_t ms, float rssi, float foff_khz);
    uint32_t last_seq() const { return this->next_ - 1; }
    size_t size() const { return this->count_; }
    size_t capacity() const { return this->buf_.size(); }
    // Frames with seq > after, oldest first, at most max. `lost` when some of
    // them were already overwritten.
    std::vector<const StoredFrame*> since(uint32_t after, size_t max, bool& lost) const;

  protected:
    std::vector<StoredFrame> buf_;
    size_t head_{0};  // next slot to write
    size_t count_{0};
    uint32_t next_{1};
};

// ---------------------------------------------------------------------------
// Rooms and names, saved on the module (fixed-size, for the preferences).

static const size_t MAX_ROOMS = 12;
static const size_t MAX_NAMES = 24;
static const size_t NAME_LEN = 24;

struct RoomCfg {
    char name[NAME_LEN]{};
    uint16_t watts{0};
    uint32_t rx_id{0};  // the receiver (radiator)
    uint32_t tx_id{0};  // the remote it is paired to
};

// Temperatures chosen per room and per mode, in tenths of °C (the remote's
// rules): confort 5.5-30.0; eco 5.5-19.0 and at most confort - 0.5; hors gel
// 5.0-10.0. Steps of 0.5 °C.
enum TempSlot : uint8_t { SLOT_CONFORT = 0, SLOT_ECO = 1, SLOT_HORS_GEL = 2 };
struct RoomTemps {
    int16_t t[12][3];
};
void temps_default(RoomTemps& rt);
// The slot of a mode (0 confort, 3 eco, 2 hors gel, 1 arrêt -> hors gel), or -1.
int mode_slot(uint8_t mode);
// Stores `tenths` for the mode's slot, after the rules (confort lowered: eco
// follows); returns what is stored.
// `max_c10`: the room's maximum temperature (caps confort, and eco below it).
int16_t set_mode_temp(RoomTemps& rt, size_t room, uint8_t mode, int16_t tenths, int16_t max_c10 = 300);
int16_t mode_temp(const RoomTemps& rt, size_t room, uint8_t mode);

// Settings per room. The radiator's functions (caps) say what it supports:
// open-window detection and power limit (55, 70 or 100 %) go to it in each
// report only when ticked; without any, the module sends the short report of the
// bidirectional remote. The maximum temperature (5.5-30 °C) and the probe
// correction are applied by the module, for every radiator.
static const uint8_t CAP_WINDOW = 0x01;
static const uint8_t CAP_POWER = 0x02;
// Energy: the power limit (55, 70 %) also reduces the estimated consumption. Off by default: does the
// receiver count the limited time, or the time it asks for heat? (to check on site).
static const uint8_t CAP_ENERGY_LIMIT = 0x04;
struct RoomOpts {
    int16_t max_c10{300};
    uint8_t power{100};
    uint8_t window{1};
    uint8_t caps{0};
    int8_t offset_c10{0};  // probe correction, -30..30 (added to the temperature shown)
};
struct RoomOptsStore {
    RoomOpts r[12]{};
};
// 55, 70 or 100: the remote's choices, the nearest one.
uint8_t power_step(int pct);
// Stores the maximum (rounded to 0.5, 5.5-30) and caps the room's confort and
// eco temperatures to it; returns what is stored.
int16_t set_max_temp(RoomTemps& rt, RoomOpts& o, size_t room, int16_t tenths);

// A receiver that no longer hears its master reports every minute instead of
// every 3 (its LED blinks fast), about 68 minutes after the last contact.
// Spontaneous reports only (not the answers to the module): frames less than
// 5 s apart are one report (it sends each three times).
class LinkWatch {
  public:
    void report(uint32_t now_ms, bool answer);
    bool lost() const { return this->lost_; }

  protected:
    uint32_t last_ms_{0};   // last spontaneous report
    uint32_t burst_ms_{0};  // last frame (any)
    uint8_t short_gaps_{0};
    bool lost_{false};
};

struct RoomsStore {
    uint8_t n{0};
    RoomCfg rooms[MAX_ROOMS]{};
};

struct NameEntry {
    uint32_t id{0};
    char name[NAME_LEN]{};
};

struct NamesStore {
    uint8_t n{0};
    NameEntry e[MAX_NAMES]{};
};

// Copies at most NAME_LEN-1 bytes, never cutting a UTF-8 character.
void copy_name(char* dst, const std::string& src);
// index < 0: add. Returns false when full or index out of range.
bool set_room(RoomsStore& s, int index, const std::string& name, uint16_t watts, uint32_t rx, uint32_t tx);
bool remove_room(RoomsStore& s, size_t index);
// Empty name: removes the entry. Returns false when full.
bool set_name(NamesStore& s, uint32_t id, const std::string& name);
std::string get_name(const NamesStore& s, uint32_t id);

// ---------------------------------------------------------------------------
// History: one sample per room every few minutes, in a shared ring.

static const int16_t NO_TEMP = INT16_MIN;

// Series of the outdoor temperature (weather) in the history, beside the rooms.
static const uint8_t ROOM_OUTDOOR = 0xfe;

struct Sample {
    uint32_t minute{0};  // minutes since boot
    uint8_t room{0};
    uint8_t mode{0xff};
    uint8_t power{0xff};    // % of heating, 0xff unknown
    int16_t temp{NO_TEMP};  // 0.1 C
    int16_t set{NO_TEMP};   // 0.1 C
};

class History {
  public:
    explicit History(size_t capacity) : buf_(capacity) {}
    void add(const Sample& s);
    // Samples of `room` (all rooms if < 0) with minute >= from, oldest first.
    std::vector<Sample> query(int room, uint32_t from_minute) const;
    size_t size() const { return this->count_; }
    size_t capacity() const { return this->buf_.size(); }
    // Forgets a room's samples (room removed) and shifts the higher indexes down
    // (not the special series from 0xf0 up, such as the outdoor temperature).
    void drop_room(uint8_t room);
    // For saving in flash: the samples oldest first, 12 bytes each, after a
    // 6-byte header (magic "TH", version, count). load() returns false and keeps
    // nothing on a bad blob.
    std::vector<uint8_t> serialize() const;
    // Same bytes, written in small pieces (no copy of the whole history in memory).
    void serialize_to(const std::function<void(const uint8_t*, size_t)>& out) const;
    bool load(const uint8_t* data, size_t len);

  protected:
    std::vector<Sample> buf_;
    size_t head_{0};
    size_t count_{0};
};

// History kept in a file (flash) instead of memory: a ring of 12-byte samples
// after a 16-byte header (magic "HF1", capacity, head, count). Only the samples
// not yet written stay in memory (flush() every 30 min, before a restart, or
// when 64 are waiting). The storage is abstract (tested on PC with memory).
class HistoryDevice {
  public:
    virtual ~HistoryDevice() {}
    virtual bool read(size_t offset, void* data, size_t len) = 0;
    virtual bool write(size_t offset, const void* data, size_t len) = 0;
};

// Whole house program: 1 = "Je suis là" (confort from `start` to `end`, minutes of the day, eco otherwise;
// the window may cross midnight), 2 = "Je suis absent" (frost). Returns the mode to send (0 confort,
// 3 eco, 2 frost), or 0xff: no program, or `minute` < 0 (time not known yet).
// Saturday and Sunday (`weekend`) use their own window (`wstart`, `wend`).
uint8_t house_mode_at(uint8_t prog, uint16_t start, uint16_t end, uint16_t wstart, uint16_t wend, int minute,
                      bool weekend);
// A room's own rule against the house program: 0 follows the house, 1 always eco, 2 always frost, 3 out of
// the program (set by hand). "Je suis absent" puts every room of the program in frost.
uint8_t room_rule_mode(uint8_t house_mode, uint8_t rule);
// "J'arrive le…": when to start heating a room so it reaches `target_c` at `arrival` (epoch s), heating at
// `rate_c_h` (°C per hour), never earlier than `max_h` hours before; temperature unknown (NAN): `max_h`.
uint32_t preheat_start(uint32_t arrival, float temp_c, float target_c, float rate_c_h, float max_h);
// Learned heating speed: the old one moved halfway to the new measure, kept between 0.1 and 5 °C/h.
float learn_rate(float old_rate, float measured);

// Open window seen by the module: the room temperature drops by `drop_c10` (0.1 °C) or more within
// `window_ms` while the radiator heats. Reports come every 3 min.
class WindowWatch {
  public:
    bool feed(uint32_t ms, int16_t temp_c10, int16_t drop_c10 = 10, uint32_t window_ms = 600000);
    void clear() { this->n_ = 0; }

  protected:
    uint32_t ms_[8]{};
    int16_t t_[8]{};
    uint8_t n_{0};
};

// Energy per room by local day (35 days) and month (13 months), in Wh. Days and months are ids that grow
// by one (see day_id/month_id); a slot holds its id, so an old slot is never counted twice.
struct EnergyLog {
    static const int DAYS = 35, MONTHS = 13, ROOMS = 12;
    uint16_t day_id[DAYS]{};
    uint16_t month_id[MONTHS]{};
    float day_wh[ROOMS][DAYS]{};
    float month_wh[ROOMS][MONTHS]{};
    void add(size_t room, float wh, uint16_t day, uint16_t month);
    float day(size_t room, uint16_t day) const;
    float month(size_t room, uint16_t month) const;
    void drop_room(size_t room);
};
// Ids from a local date: days since 1 Jan 2020, months since Jan 2020.
uint16_t day_id(int year, int month, int mday);
uint16_t month_id(int year, int month);
// Energy of `heat_s` seconds of heating at `watts`, in Wh; with the power limit counted when the room has
// CAP_POWER and CAP_ENERGY_LIMIT (`power` is its setting, see power_step).
double energy_wh(uint32_t heat_s, uint16_t watts, uint8_t caps, uint8_t power);

// A 12-byte sample as saved (same layout in both history formats).
Sample unpack_sample(const uint8_t* q);

class FlashHistory {
  public:
    explicit FlashHistory(size_t capacity) : capacity_(capacity) {}
    // Reads the header; a missing or different file is started empty (`fresh`).
    bool open(HistoryDevice* dev, bool& fresh);
    void add(const Sample& s);
    bool flush();
    size_t pending() const { return this->pending_.size(); }
    std::vector<Sample> query(int room, uint32_t from_minute) const;
    size_t size() const { return this->count_ + this->pending_.size(); }
    size_t capacity() const { return this->capacity_; }
    void drop_room(uint8_t room);
    // Size of the file for `capacity` samples.
    static size_t file_size(size_t capacity) { return 16 + capacity * 12; }

  protected:
    void each_(const std::function<void(Sample&, bool& changed)>& f, bool write_back) const;
    bool write_header_();
    HistoryDevice* dev_{nullptr};
    size_t capacity_;
    uint32_t head_{0};
    uint32_t count_{0};
    std::vector<Sample> pending_;
};

// Alerts of a room. silent: the radiator was heard but not for `silent_ms`, or
// never heard after the module has been up that long. cold: its last reported
// temperature (still fresh) is below the threshold.
struct RoomAlert {
    bool silent{false};
    bool cold{false};
    bool lost{false};  // the radiator signals a lost link (LinkWatch)
};
RoomAlert room_alert(bool configured, bool heard, uint32_t age_ms, bool has_temp, float temp_c, float cold_c,
                     uint32_t uptime_ms, uint32_t silent_ms);

struct Stats {
    bool has_temp{false};
    float min_c{0}, max_c{0};
    float heat_hours{0};  // full-power equivalent
    float heat_share{0};  // 0..1 of the samples with heating
    float kwh{0};
};
// Each sample stands for `interval_min` minutes.
Stats room_stats(const std::vector<Sample>& samples, uint16_t interval_min, uint16_t watts);

}  // namespace lvi
