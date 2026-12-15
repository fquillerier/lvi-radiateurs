#include "tempco_home.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace lvi {

std::string json_str(const std::string& s) {
    std::string out = "\"";
    char buf[8];
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
            out += (char)ch;
        } else if (ch < 0x20) {
            snprintf(buf, sizeof(buf), "\\u%04x", ch);
            out += buf;
        } else {
            out += (char)ch;
        }
    }
    return out + "\"";
}

std::string json_num1(float v) {
    if (std::isnan(v)) return "null";
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

// ---------------------------------------------------------------------------

void FrameRing::set_capacity(size_t n) {
    std::vector<StoredFrame>().swap(this->buf_);
    this->buf_.resize(n);
    this->buf_.shrink_to_fit();
    this->head_ = 0;
    this->count_ = 0;
}

void FrameRing::push(const std::vector<uint8_t>& p, uint32_t ms, float rssi, float foff_khz) {
    if (this->buf_.empty()) {
        this->next_++;
        return;
    }
    StoredFrame& f = this->buf_[this->head_];
    f.seq = this->next_++;
    f.ms = ms;
    f.rssi = (int8_t)(rssi < -128 ? -128 : rssi > 127 ? 127 : rssi);
    float o = foff_khz * 100.0f;
    f.foff_10hz = (int16_t)(o < -32000 ? -32000 : o > 32000 ? 32000 : o);
    f.len = (uint8_t)(p.size() > sizeof(f.data) ? sizeof(f.data) : p.size());
    memcpy(f.data, p.data(), f.len);
    this->head_ = (this->head_ + 1) % this->buf_.size();
    if (this->count_ < this->buf_.size()) this->count_++;
}

std::vector<const StoredFrame*> FrameRing::since(uint32_t after, size_t max, bool& lost) const {
    std::vector<const StoredFrame*> out;
    lost = false;
    if (this->count_ == 0) return out;
    size_t start = (this->head_ + this->buf_.size() - this->count_) % this->buf_.size();
    uint32_t oldest = this->buf_[start].seq;
    if (after + 1 < oldest && after != 0) lost = true;
    for (size_t k = 0; k < this->count_ && out.size() < max; k++) {
        const StoredFrame& f = this->buf_[(start + k) % this->buf_.size()];
        if (f.seq > after) out.push_back(&f);
    }
    return out;
}

// ---------------------------------------------------------------------------

void copy_name(char* dst, const std::string& src) {
    size_t n = src.size() < NAME_LEN - 1 ? src.size() : NAME_LEN - 1;
    // Don't cut a UTF-8 character: back off over continuation bytes.
    if (n < src.size())
        while (n > 0 && ((unsigned char)src[n] & 0xc0) == 0x80) n--;
    memcpy(dst, src.data(), n);
    memset(dst + n, 0, NAME_LEN - n);
}

bool set_room(RoomsStore& s, int index, const std::string& name, uint16_t watts, uint32_t rx, uint32_t tx) {
    RoomCfg* r;
    if (index < 0) {
        if (s.n >= MAX_ROOMS) return false;
        r = &s.rooms[s.n++];
    } else {
        if ((size_t)index >= s.n) return false;
        r = &s.rooms[index];
    }
    copy_name(r->name, name);
    r->watts = watts;
    r->rx_id = rx;
    r->tx_id = tx;
    return true;
}

bool remove_room(RoomsStore& s, size_t index) {
    if (index >= s.n) return false;
    for (size_t i = index; i + 1 < s.n; i++) s.rooms[i] = s.rooms[i + 1];
    s.rooms[--s.n] = RoomCfg{};
    return true;
}

bool set_name(NamesStore& s, uint32_t id, const std::string& name) {
    for (size_t i = 0; i < s.n; i++) {
        if (s.e[i].id != id) continue;
        if (name.empty()) {
            for (size_t k = i; k + 1 < s.n; k++) s.e[k] = s.e[k + 1];
            s.e[--s.n] = NameEntry{};
        } else {
            copy_name(s.e[i].name, name);
        }
        return true;
    }
    if (name.empty()) return true;
    if (s.n >= MAX_NAMES) return false;
    s.e[s.n].id = id;
    copy_name(s.e[s.n].name, name);
    s.n++;
    return true;
}

std::string get_name(const NamesStore& s, uint32_t id) {
    for (size_t i = 0; i < s.n; i++)
        if (s.e[i].id == id) return std::string(s.e[i].name, strnlen(s.e[i].name, NAME_LEN));
    return "";
}

// ---------------------------------------------------------------------------

void History::add(const Sample& s) {
    this->buf_[this->head_] = s;
    this->head_ = (this->head_ + 1) % this->buf_.size();
    if (this->count_ < this->buf_.size()) this->count_++;
}

std::vector<Sample> History::query(int room, uint32_t from_minute) const {
    std::vector<Sample> out;
    size_t start = (this->head_ + this->buf_.size() - this->count_) % this->buf_.size();
    for (size_t k = 0; k < this->count_; k++) {
        const Sample& s = this->buf_[(start + k) % this->buf_.size()];
        if ((room < 0 || s.room == room) && s.minute >= from_minute) out.push_back(s);
    }
    return out;
}

void History::drop_room(uint8_t room) {
    std::vector<Sample> keep = this->query(-1, 0);
    this->head_ = 0;
    this->count_ = 0;
    for (Sample s : keep) {
        if (s.room == room) continue;
        if (s.room > room && s.room < 0xf0) s.room--;
        this->add(s);
    }
}

void History::serialize_to(const std::function<void(const uint8_t*, size_t)>& out) const {
    const uint8_t head[6] = {'T', 'H', 1, 0, (uint8_t)(this->count_ & 0xff), (uint8_t)(this->count_ >> 8)};
    out(head, sizeof(head));
    if (this->count_ == 0) return;
    uint8_t b[12 * 32];
    size_t n = 0, size = this->buf_.size(), start = (this->head_ + size - this->count_) % size;
    for (size_t k = 0; k < this->count_; k++) {
        const Sample& s = this->buf_[(start + k) % size];
        uint8_t* q = b + n * 12;
        for (int sh = 0; sh < 4; sh++) q[sh] = (uint8_t)(s.minute >> (8 * sh));
        q[4] = s.room;
        q[5] = s.mode;
        q[6] = s.power;
        q[7] = 0;
        q[8] = (uint8_t)(s.temp & 0xff);
        q[9] = (uint8_t)((uint16_t)s.temp >> 8);
        q[10] = (uint8_t)(s.set & 0xff);
        q[11] = (uint8_t)((uint16_t)s.set >> 8);
        if (++n == 32) {
            out(b, n * 12);
            n = 0;
        }
    }
    if (n) out(b, n * 12);
}

std::vector<uint8_t> History::serialize() const {
    std::vector<uint8_t> out;
    out.reserve(6 + this->count_ * 12);
    this->serialize_to([&out](const uint8_t* p, size_t n) { out.insert(out.end(), p, p + n); });
    return out;
}

static void pack_sample(const Sample& s, uint8_t* q) {
    for (int sh = 0; sh < 4; sh++) q[sh] = (uint8_t)(s.minute >> (8 * sh));
    q[4] = s.room;
    q[5] = s.mode;
    q[6] = s.power;
    q[7] = 0;
    q[8] = (uint8_t)(s.temp & 0xff);
    q[9] = (uint8_t)((uint16_t)s.temp >> 8);
    q[10] = (uint8_t)(s.set & 0xff);
    q[11] = (uint8_t)((uint16_t)s.set >> 8);
}

Sample unpack_sample(const uint8_t* q) {
    Sample s;
    s.minute = (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24;
    s.room = q[4];
    s.mode = q[5];
    s.power = q[6];
    s.temp = (int16_t)(q[8] | q[9] << 8);
    s.set = (int16_t)(q[10] | q[11] << 8);
    return s;
}

static const uint8_t ROOM_DELETED = 0xfd;

bool FlashHistory::write_header_() {
    uint8_t h[16] = {'H', 'F', '1', 0};
    uint32_t v[3] = {(uint32_t)this->capacity_, this->head_, this->count_};
    for (int k = 0; k < 3; k++)
        for (int b = 0; b < 4; b++) h[4 + k * 4 + b] = (uint8_t)(v[k] >> (8 * b));
    return this->dev_->write(0, h, sizeof(h));
}

bool FlashHistory::open(HistoryDevice* dev, bool& fresh) {
    this->dev_ = dev;
    this->pending_.clear();
    uint8_t h[16];
    fresh = true;
    if (dev->read(0, h, sizeof(h)) && h[0] == 'H' && h[1] == 'F' && h[2] == '1') {
        uint32_t v[3];
        for (int k = 0; k < 3; k++)
            v[k] = (uint32_t)h[4 + k * 4] | (uint32_t)h[5 + k * 4] << 8 | (uint32_t)h[6 + k * 4] << 16 |
                   (uint32_t)h[7 + k * 4] << 24;
        if (v[0] == this->capacity_ && v[1] < v[0] && v[2] <= v[0]) {
            this->head_ = v[1];
            this->count_ = v[2];
            fresh = false;
            return true;
        }
    }
    this->head_ = 0;
    this->count_ = 0;
    return this->write_header_();
}

void FlashHistory::add(const Sample& s) {
    this->pending_.push_back(s);
    if (this->pending_.size() >= 64) this->flush();
    // Never more than the file holds, even if writing fails.
    if (this->pending_.size() > this->capacity_) this->pending_.erase(this->pending_.begin());
}

bool FlashHistory::flush() {
    if (this->dev_ == nullptr || this->pending_.empty()) return true;
    bool ok = true;
    for (const Sample& s : this->pending_) {
        uint8_t q[12];
        pack_sample(s, q);
        ok &= this->dev_->write(16 + (size_t)this->head_ * 12, q, sizeof(q));
        this->head_ = (uint32_t)((this->head_ + 1) % this->capacity_);
        if (this->count_ < this->capacity_) this->count_++;
    }
    ok &= this->write_header_();
    if (ok) this->pending_.clear();
    return ok;
}

// Visits the samples in the file, oldest first, by pieces of 32; `write_back`
// saves the pieces the visitor changed.
void FlashHistory::each_(const std::function<void(Sample&, bool& changed)>& f, bool write_back) const {
    if (this->dev_ == nullptr || this->count_ == 0) return;
    uint8_t b[12 * 32];
    size_t start = (this->head_ + this->capacity_ - this->count_) % this->capacity_;
    size_t k = 0;
    while (k < this->count_) {
        size_t pos = (start + k) % this->capacity_;
        size_t n = this->count_ - k;
        if (n > 32) n = 32;
        if (n > this->capacity_ - pos) n = this->capacity_ - pos;  // up to the end of the file, then from 0
        if (!this->dev_->read(16 + pos * 12, b, n * 12)) return;
        bool changed = false;
        for (size_t j = 0; j < n; j++) {
            Sample s = unpack_sample(b + j * 12);
            bool c = false;
            f(s, c);
            if (c) {
                pack_sample(s, b + j * 12);
                changed = true;
            }
        }
        if (write_back && changed) this->dev_->write(16 + pos * 12, b, n * 12);
        k += n;
    }
}

std::vector<Sample> FlashHistory::query(int room, uint32_t from_minute) const {
    std::vector<Sample> out;
    auto keep = [&](const Sample& s) {
        if (s.room != ROOM_DELETED && (room < 0 || s.room == room) && s.minute >= from_minute) out.push_back(s);
    };
    this->each_([&](Sample& s, bool&) { keep(s); }, false);
    for (const Sample& s : this->pending_) keep(s);
    return out;
}

void FlashHistory::drop_room(uint8_t room) {
    auto fix = [room](Sample& s, bool& c) {
        if (s.room == room) {
            s.room = ROOM_DELETED;
            c = true;
        } else if (s.room > room && s.room < 0xf0) {
            s.room--;
            c = true;
        }
    };
    this->each_(fix, true);
    std::vector<Sample> keep;
    for (Sample s : this->pending_) {
        bool c = false;
        fix(s, c);
        if (s.room != ROOM_DELETED) keep.push_back(s);
    }
    this->pending_.swap(keep);
}

bool History::load(const uint8_t* data, size_t len) {
    if (len < 6 || data[0] != 'T' || data[1] != 'H' || data[2] != 1) return false;
    size_t n = data[4] | data[5] << 8;
    if (len != 6 + n * 12) return false;
    this->head_ = 0;
    this->count_ = 0;
    // Keep the newest if the ring got smaller.
    size_t skip = n > this->buf_.size() ? n - this->buf_.size() : 0;
    for (size_t k = skip; k < n; k++) {
        const uint8_t* b = data + 6 + k * 12;
        Sample s;
        s.minute = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
        s.room = b[4];
        s.mode = b[5];
        s.power = b[6];
        s.temp = (int16_t)(b[8] | b[9] << 8);
        s.set = (int16_t)(b[10] | b[11] << 8);
        this->add(s);
    }
    return true;
}

RoomAlert room_alert(bool configured, bool heard, uint32_t age_ms, bool has_temp, float temp_c, float cold_c,
                     uint32_t uptime_ms, uint32_t silent_ms) {
    RoomAlert a;
    if (!configured) return a;
    a.silent = heard ? age_ms > silent_ms : uptime_ms > silent_ms;
    a.cold = heard && !a.silent && has_temp && temp_c < cold_c;
    return a;
}

Stats room_stats(const std::vector<Sample>& samples, uint16_t interval_min, uint16_t watts) {
    Stats st;
    size_t n_power = 0, n_on = 0;
    for (const Sample& s : samples) {
        if (s.temp != NO_TEMP) {
            float c = s.temp / 10.0f;
            if (!st.has_temp) {
                st.min_c = st.max_c = c;
                st.has_temp = true;
            } else {
                st.min_c = c < st.min_c ? c : st.min_c;
                st.max_c = c > st.max_c ? c : st.max_c;
            }
        }
        if (s.power != 0xff) {
            n_power++;
            if (s.power > 0) n_on++;
            st.heat_hours += (s.power / 100.0f) * interval_min / 60.0f;
        }
    }
    st.heat_share = n_power > 0 ? (float)n_on / (float)n_power : 0;
    st.kwh = st.heat_hours * watts / 1000.0f;
    return st;
}

// ---------------------------------------------------------------------------
// Temperatures per room and mode

static int16_t clamp_half(int16_t v, int16_t lo, int16_t hi) {
    v = (int16_t)(((v + (v >= 0 ? 2 : -2)) / 5) * 5);  // nearest 0.5 °C
    return v < lo ? lo : v > hi ? hi : v;
}

void temps_default(RoomTemps& rt) {
    for (auto& r : rt.t) {
        r[SLOT_CONFORT] = 190;
        r[SLOT_ECO] = 160;
        r[SLOT_HORS_GEL] = 70;
    }
}

int mode_slot(uint8_t mode) {
    switch (mode) {
        case 0x00:
            return SLOT_CONFORT;
        case 0x03:
            return SLOT_ECO;
        case 0x01:
        case 0x02:
            return SLOT_HORS_GEL;
        default:
            return -1;
    }
}

static int16_t eco_max(int16_t confort) { return confort - 5 < 190 ? (int16_t)(confort - 5) : (int16_t)190; }

int16_t set_mode_temp(RoomTemps& rt, size_t room, uint8_t mode, int16_t tenths, int16_t max_c10) {
    int slot = mode_slot(mode);
    if (room >= 12 || slot < 0) return 0;
    int16_t* r = rt.t[room];
    if (max_c10 < 55 || max_c10 > 300) max_c10 = 300;
    if (slot == SLOT_CONFORT) {
        r[SLOT_CONFORT] = clamp_half(tenths, 55, max_c10);
        int16_t hi = eco_max(r[SLOT_CONFORT]);
        r[SLOT_ECO] = clamp_half(r[SLOT_ECO], hi < 55 ? hi : 55, hi);
    } else if (slot == SLOT_ECO) {
        int16_t hi = eco_max(r[SLOT_CONFORT]);
        r[SLOT_ECO] = clamp_half(tenths, hi < 55 ? hi : 55, hi);
    } else {
        r[SLOT_HORS_GEL] = clamp_half(tenths, 50, 100);
    }
    return r[slot];
}

uint8_t power_step(int pct) {
    if (pct < 63) return 55;
    return pct < 85 ? 70 : 100;
}

int16_t set_max_temp(RoomTemps& rt, RoomOpts& o, size_t room, int16_t tenths) {
    o.max_c10 = clamp_half(tenths, 55, 300);
    if (room < 12 && rt.t[room][SLOT_CONFORT] > o.max_c10) set_mode_temp(rt, room, 0x00, o.max_c10, o.max_c10);
    return o.max_c10;
}

void LinkWatch::report(uint32_t now_ms, bool answer) {
    bool same = this->burst_ms_ != 0 && now_ms - this->burst_ms_ < 5000;
    this->burst_ms_ = now_ms;
    if (same || answer) return;
    if (this->last_ms_ != 0) {
        uint32_t gap = now_ms - this->last_ms_;
        if (gap < 100000) {
            if (this->short_gaps_ < 255) this->short_gaps_++;
        } else if (gap > 150000) {
            this->short_gaps_ = 0;
            this->lost_ = false;
        }
        if (this->short_gaps_ >= 2) this->lost_ = true;
    }
    this->last_ms_ = now_ms;
}

int16_t mode_temp(const RoomTemps& rt, size_t room, uint8_t mode) {
    int slot = mode_slot(mode);
    return room < 12 && slot >= 0 ? rt.t[room][slot] : 0;
}

uint8_t house_mode_at(uint8_t prog, uint16_t start, uint16_t end, uint16_t wstart, uint16_t wend, int minute,
                      bool weekend) {
    if (prog == 2) return 0x02;
    if (prog != 1 || minute < 0) return 0xff;
    uint16_t a = weekend ? wstart : start, b = weekend ? wend : end;
    bool confort = a <= b ? (minute >= a && minute < b) : (minute >= a || minute < b);
    return confort ? 0x00 : 0x03;
}

uint8_t room_rule_mode(uint8_t house_mode, uint8_t rule) {
    if (house_mode == 0xff || rule == 3) return 0xff;
    if (house_mode == 0x02 || rule == 2) return 0x02;
    if (rule == 1) return 0x03;
    return house_mode;
}

uint32_t preheat_start(uint32_t arrival, float temp_c, float target_c, float rate_c_h, float max_h) {
    float h = max_h;
    if (temp_c == temp_c && rate_c_h > 0) {  // temp_c == temp_c : pas NAN
        h = (target_c - temp_c) / rate_c_h;
        if (h < 0) h = 0;
        if (h > max_h) h = max_h;
    }
    uint32_t s = (uint32_t)(h * 3600.0f);
    return arrival > s ? arrival - s : 0;
}

float learn_rate(float old_rate, float measured) {
    float r = old_rate > 0 ? (old_rate + measured) / 2 : measured;
    return r < 0.1f ? 0.1f : r > 5.0f ? 5.0f : r;
}

bool WindowWatch::feed(uint32_t ms, int16_t t, int16_t drop, uint32_t window_ms) {
    if (this->n_ == 8) {
        for (int k = 0; k < 7; k++) {
            this->ms_[k] = this->ms_[k + 1];
            this->t_[k] = this->t_[k + 1];
        }
        this->n_ = 7;
    }
    this->ms_[this->n_] = ms;
    this->t_[this->n_] = t;
    this->n_++;
    int16_t hi = t;
    for (int k = 0; k < this->n_; k++)
        if (ms - this->ms_[k] <= window_ms && this->t_[k] > hi) hi = this->t_[k];
    return hi - t >= drop;
}

static int jours_avant(int year, int month) {  // jours du 1er janvier 2020 au 1er du mois (month 1..12)
    static const int cum[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    int d = 0;
    for (int y = 2020; y < year; y++) d += (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365;
    bool bis = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return d + cum[month - 1] + (bis && month > 2 ? 1 : 0);
}

uint16_t day_id(int year, int month, int mday) { return (uint16_t)(jours_avant(year, month) + mday - 1); }
uint16_t month_id(int year, int month) { return (uint16_t)((year - 2020) * 12 + month - 1); }

void EnergyLog::add(size_t room, float wh, uint16_t day, uint16_t month) {
    if (room >= ROOMS) return;
    int sd = day % DAYS, sm = month % MONTHS;
    if (this->day_id[sd] != day) {  // nouveau jour dans cette case : elle repart de zéro pour toutes les pièces
        this->day_id[sd] = day;
        for (int r = 0; r < ROOMS; r++) this->day_wh[r][sd] = 0;
    }
    if (this->month_id[sm] != month) {
        this->month_id[sm] = month;
        for (int r = 0; r < ROOMS; r++) this->month_wh[r][sm] = 0;
    }
    this->day_wh[room][sd] += wh;
    this->month_wh[room][sm] += wh;
}

float EnergyLog::day(size_t room, uint16_t day) const {
    int sd = day % DAYS;
    return room < ROOMS && this->day_id[sd] == day ? this->day_wh[room][sd] : 0;
}

float EnergyLog::month(size_t room, uint16_t month) const {
    int sm = month % MONTHS;
    return room < ROOMS && this->month_id[sm] == month ? this->month_wh[room][sm] : 0;
}

void EnergyLog::drop_room(size_t room) {
    for (size_t r = room; r + 1 < (size_t)ROOMS; r++) {
        for (int k = 0; k < DAYS; k++) this->day_wh[r][k] = this->day_wh[r + 1][k];
        for (int k = 0; k < MONTHS; k++) this->month_wh[r][k] = this->month_wh[r + 1][k];
    }
    for (int k = 0; k < DAYS; k++) this->day_wh[ROOMS - 1][k] = 0;
    for (int k = 0; k < MONTHS; k++) this->month_wh[ROOMS - 1][k] = 0;
}

double energy_wh(uint32_t heat_s, uint16_t watts, uint8_t caps, uint8_t power) {
    double part = (caps & CAP_POWER) && (caps & CAP_ENERGY_LIMIT) ? power_step(power) / 100.0 : 1.0;
    return heat_s * (double)watts * part / 3600.0;
}

}  // namespace lvi
