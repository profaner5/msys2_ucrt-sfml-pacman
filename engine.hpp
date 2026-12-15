#pragma once
// Custom engine for Pac-Man (header-only, single translation unit).
// Components: Map (multi-format / multi-encoding loader), PathFinder (BFS),
// SoundSynth (procedural sounds, no files), Ghost (4 AIs), Game (loop).
#include <SFML/Graphics.hpp>
#include <SFML/Audio.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <optional>
#include <queue>
#include <sstream>
#include <string>
#include <vector>

namespace pacman {

constexpr int TILE_SIZE = 24;

struct Point {
    int x = 0;
    int y = 0;
    bool operator==(const Point& o) const { return x == o.x && y == o.y; }
};

// Tile values: 0 = dot, 1 = wall, 2 = empty (eaten / house / tunnel).
class Map {
public:
    int width = 19;
    int height = 21;
    std::vector<int> tiles; // row-major: tiles[y * width + x]
    Point pacSpawn{9, 16};
    std::vector<Point> ghostSpawns;
    std::string source = "builtin";

    bool inBounds(int x, int y) const { return x >= 0 && x < width && y >= 0 && y < height; }
    int at(int x, int y) const {
        if (!inBounds(x, y)) return 1; // out of bounds counts as wall
        return tiles[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
    }
    void set(int x, int y, int v) {
        if (inBounds(x, y)) tiles[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = v;
    }
    bool isWall(int x, int y) const { return at(x, y) == 1; }

    static Map builtin() {
        Map m;
        m.width = 19;
        m.height = 21;
        m.source = "builtin";
        m.tiles = {
            1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,
            1,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,1,
            1,0,1,1,0,1,1,1,0,1,0,1,1,1,0,1,1,0,1,
            1,0,1,1,0,1,1,1,0,1,0,1,1,1,0,1,1,0,1,
            1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,
            1,0,1,1,0,1,0,1,1,1,1,1,0,1,0,1,1,0,1,
            1,0,0,0,0,1,0,0,0,1,0,0,0,1,0,0,0,0,1,
            1,1,1,1,0,1,1,1,2,1,2,1,1,1,0,1,1,1,1,
            2,2,2,1,0,1,2,2,2,2,2,2,2,1,0,1,2,2,2,
            1,1,1,1,0,1,2,1,1,2,1,1,2,1,0,1,1,1,1,
            2,2,2,2,0,2,2,1,2,2,2,1,2,2,0,2,2,2,2,
            1,1,1,1,0,1,2,1,1,1,1,1,2,1,0,1,1,1,1,
            2,2,2,1,0,1,2,2,2,2,2,2,2,1,0,1,2,2,2,
            1,1,1,1,0,1,0,1,1,1,1,1,0,1,0,1,1,1,1,
            1,0,0,0,0,0,0,0,0,1,0,0,0,0,0,0,0,0,1,
            1,0,1,1,0,1,1,1,0,1,0,1,1,1,0,1,1,0,1,
            1,0,0,1,0,0,0,0,0,2,0,0,0,0,0,1,0,0,1,
            1,1,0,1,0,1,0,1,1,1,1,1,0,1,0,1,0,1,1,
            1,0,0,0,0,1,0,0,0,1,0,0,0,1,0,0,0,0,1,
            1,0,1,1,1,1,1,1,0,1,0,1,1,1,1,1,1,0,1,
            1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1
        };
        m.pacSpawn = {9, 16};
        m.ghostSpawns = {{9, 8}, {9, 9}, {8, 9}, {10, 9}};
        return m;
    }

    // Auto-detect format by extension (.json -> JSON, otherwise TXT)
    // and encoding by BOM (UTF-8 / UTF-16LE / UTF-16BE / raw bytes).
    static std::optional<Map> loadFromFile(const std::string& path) {
        std::string text;
        if (!readFileDecoded(path, text)) return std::nullopt;
        std::string lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.size() >= 5 && lower.compare(lower.size() - 5, 5, ".json") == 0)
            return loadJson(text, path);
        return loadTxt(text, path);
    }

private:
    static bool readFileDecoded(const std::string& path, std::string& out) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (bytes.empty()) return false;
        // UTF-8 BOM
        if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
            out.assign(reinterpret_cast<const char*>(bytes.data() + 3), bytes.size() - 3);
            return true;
        }
        // UTF-16LE BOM
        if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
            out.clear();
            for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
                unsigned int cp = bytes[i] | (static_cast<unsigned int>(bytes[i + 1]) << 8);
                out.push_back(cp < 128 ? static_cast<char>(cp) : '?');
            }
            return true;
        }
        // UTF-16BE BOM
        if (bytes.size() >= 2 && bytes[0] == 0xFE && bytes[1] == 0xFF) {
            out.clear();
            for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
                unsigned int cp = (static_cast<unsigned int>(bytes[i]) << 8) | bytes[i + 1];
                out.push_back(cp < 128 ? static_cast<char>(cp) : '?');
            }
            return true;
        }
        // Raw bytes (UTF-8 / CP1251 ASCII-compatible for map chars).
        out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return true;
    }

    static void fillDefaultSpawns(Map& m) {
        if (!m.inBounds(m.pacSpawn.x, m.pacSpawn.y) || m.isWall(m.pacSpawn.x, m.pacSpawn.y)) {
            m.pacSpawn = {m.width / 2, m.height - 5};
            if (m.isWall(m.pacSpawn.x, m.pacSpawn.y)) {
                for (int y = m.height - 1; y >= 0 && m.isWall(m.pacSpawn.x, m.pacSpawn.y); --y)
                    m.pacSpawn.y = y;
            }
        }
        if (m.ghostSpawns.empty()) {
            Point c{m.width / 2, m.height / 2};
            m.ghostSpawns = {c, {c.x, c.y + 1}, {c.x - 1, c.y + 1}, {c.x + 1, c.y + 1}};
        }
        while (m.ghostSpawns.size() < 4) m.ghostSpawns.push_back(m.ghostSpawns.back());
    }

    static std::optional<Map> loadTxt(const std::string& text, const std::string& path) {
        std::vector<std::string> lines;
        std::istringstream ss(text);
        std::string line;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
        }
        while (!lines.empty() && lines.back().empty()) lines.pop_back();
        if (lines.empty()) return std::nullopt;
        size_t w = 0;
        for (const auto& l : lines) w = std::max(w, l.size());
        if (w == 0) return std::nullopt;
        Map m;
        m.width = static_cast<int>(w);
        m.height = static_cast<int>(lines.size());
        m.source = "txt:" + path;
        m.tiles.assign(static_cast<size_t>(m.width) * static_cast<size_t>(m.height), 2);
        bool hasPac = false;
        for (int y = 0; y < m.height; ++y) {
            const std::string& row = lines[static_cast<size_t>(y)];
            for (int x = 0; x < m.width; ++x) {
                char c = (x < static_cast<int>(row.size())) ? row[static_cast<size_t>(x)] : ' ';
                int v = 2;
                if (c == '#') v = 1;
                else if (c == '.') v = 0;
                else if (c == 'P') { v = 2; m.pacSpawn = {x, y}; hasPac = true; }
                else if (c == 'G') { v = 2; m.ghostSpawns.push_back({x, y}); }
                else v = 2;
                m.set(x, y, v);
            }
        }
        (void)hasPac;
        fillDefaultSpawns(m);
        return m;
    }

    static bool parseIntAfter(const std::string& text, const std::string& key, int& out) {
        size_t pos = text.find(key);
        if (pos == std::string::npos) return false;
        pos = text.find(':', pos);
        if (pos == std::string::npos) return false;
        ++pos;
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r' || text[pos] == '\n')) ++pos;
        size_t start = pos;
        if (pos < text.size() && text[pos] == '-') ++pos;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
        if (pos == start) return false;
        out = std::stoi(text.substr(start, pos - start));
        return true;
    }

    static std::optional<Map> loadJson(const std::string& text, const std::string& path) {
        int w = 0, h = 0;
        if (!parseIntAfter(text, "\"width\"", w) || !parseIntAfter(text, "\"height\"", h)) return std::nullopt;
        if (w <= 0 || h <= 0 || w > 200 || h > 200) return std::nullopt;
        size_t pos = text.find("\"tiles\"");
        if (pos == std::string::npos) return std::nullopt;
        pos = text.find('[', pos);
        if (pos == std::string::npos) return std::nullopt;
        ++pos;
        std::vector<int> vals;
        while (pos < text.size() && text[pos] != ']') {
            if (text[pos] == '-' || (text[pos] >= '0' && text[pos] <= '9')) {
                size_t start = pos;
                if (text[pos] == '-') ++pos;
                while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') ++pos;
                vals.push_back(std::stoi(text.substr(start, pos - start)));
            } else {
                ++pos;
            }
        }
        if (vals.size() != static_cast<size_t>(w) * static_cast<size_t>(h)) return std::nullopt;
        Map m;
        m.width = w;
        m.height = h;
        m.source = "json:" + path;
        m.tiles = vals;
        for (auto& v : m.tiles) if (v != 0 && v != 1) v = 2;
        fillDefaultSpawns(m);
        return m;
    }
};

// BFS pathfinding on the tile grid (tunnel wrap included).
class PathFinder {
public:
    static std::vector<Point> findPath(const Map& map, Point start, Point goal) {
        if (!map.inBounds(start.x, start.y) || !map.inBounds(goal.x, goal.y)) return {};
        if (start == goal) return {};
        const int w = map.width, h = map.height;
        std::vector<int> prev(static_cast<size_t>(w) * static_cast<size_t>(h), -2);
        auto idx = [&](int x, int y) { return y * w + x; };
        std::queue<Point> q;
        q.push(start);
        prev[static_cast<size_t>(idx(start.x, start.y))] = -1;
        const int dx[4] = {1, -1, 0, 0};
        const int dy[4] = {0, 0, 1, -1};
        while (!q.empty()) {
            Point cur = q.front(); q.pop();
            if (cur == goal) break;
            for (int d = 0; d < 4; ++d) {
                int nx = cur.x + dx[d];
                int ny = cur.y + dy[d];
                // Tunnel wrap: left/right edges connect.
                if (nx < 0) nx = w - 1;
                if (nx >= w) nx = 0;
                if (ny < 0 || ny >= h) continue;
                if (prev[static_cast<size_t>(idx(nx, ny))] != -2) continue;
                if (map.isWall(nx, ny)) continue;
                prev[static_cast<size_t>(idx(nx, ny))] = idx(cur.x, cur.y);
                q.push({nx, ny});
            }
        }
        if (prev[static_cast<size_t>(idx(goal.x, goal.y))] == -2) return {};
        std::vector<Point> path;
        int cur = idx(goal.x, goal.y);
        while (cur != -1 && cur != idx(start.x, start.y)) {
            path.push_back({cur % w, cur / w});
            cur = prev[static_cast<size_t>(cur)];
        }
        std::reverse(path.begin(), path.end());
        return path;
    }

    static Point nextStep(const Map& map, Point start, Point goal) {
        auto p = findPath(map, start, goal);
        if (p.empty()) return start;
        return p.front();
    }
};

// Procedural sounds: no audio files needed, samples generated in code.
class SoundSynth {
public:
    SoundSynth() {
        // NOTE: buffers must outlive sounds; members declared in order below.
        initBuffers();
        wakaSound_.setBuffer(wakaBuf_);
        deathSound_.setBuffer(deathBuf_);
        winSound_.setBuffer(winBuf_);
    }
    void playWaka() { wakaSound_.play(); }
    void playDeath() { deathSound_.play(); }
    void playWin() { winSound_.play(); }

private:
    static constexpr unsigned int kRate = 44100;
    static std::vector<std::int16_t> makeSweep(double f0, double f1, double seconds) {
        size_t n = static_cast<size_t>(seconds * kRate);
        std::vector<std::int16_t> s(n);
        double phase = 0.0;
        for (size_t i = 0; i < n; ++i) {
            double t = static_cast<double>(i) / static_cast<double>(n);
            double f = f0 + (f1 - f0) * t;
            phase += 2.0 * 3.141592653589793 * f / static_cast<double>(kRate);
            double env = 1.0 - t * 0.5; // gentle fade-out
            s[i] = static_cast<std::int16_t>(12000.0 * env * std::sin(phase));
        }
        return s;
    }
    static std::vector<std::int16_t> makeMelody(const std::vector<double>& freqs, double noteSec) {
        std::vector<std::int16_t> s;
        for (double f : freqs) {
            auto part = makeSweep(f, f, noteSec);
            s.insert(s.end(), part.begin(), part.end());
        }
        return s;
    }
    void initBuffers() {
        auto waka = makeSweep(600.0, 300.0, 0.08);
        wakaBuf_.loadFromSamples(waka.data(), static_cast<uint64_t>(waka.size()), 1, kRate, {sf::SoundChannel::Mono});
        auto death = makeSweep(800.0, 100.0, 0.5);
        deathBuf_.loadFromSamples(death.data(), static_cast<uint64_t>(death.size()), 1, kRate, {sf::SoundChannel::Mono});
        auto win = makeMelody({523.0, 659.0, 784.0, 1046.0}, 0.1);
        winBuf_.loadFromSamples(win.data(), static_cast<uint64_t>(win.size()), 1, kRate, {sf::SoundChannel::Mono});
    }
    sf::SoundBuffer wakaBuf_;
    sf::SoundBuffer deathBuf_;
    sf::SoundBuffer winBuf_;
    sf::Sound wakaSound_;
    sf::Sound deathSound_;
    sf::Sound winSound_;
};

enum class GhostKind { Blinky, Pinky, Inky, Clyde };
enum class GhostMode { Scatter, Chase };

class Ghost {
public:
    GhostKind kind;
    sf::Color color;
    float px = 0, py = 0;
    int dirX = 0, dirY = 0;
    float speed = 1.6f;
    bool released = false;
    float releaseTimer = 0.0f;
    Point scatterCorner{0, 0};

    Ghost(GhostKind k, sf::Color c, Point corner, float releaseDelay)
        : kind(k), color(c), scatterCorner(corner), releaseDelay_(releaseDelay) {}

    void reset(Point spawn) {
        px = static_cast<float>(spawn.x * TILE_SIZE + TILE_SIZE / 2.0f);
        py = static_cast<float>(spawn.y * TILE_SIZE + TILE_SIZE / 2.0f);
        dirX = 0; dirY = 0;
        releaseTimer = releaseDelay_;
        released = (releaseDelay_ <= 0.0f);
    }

    Point tile() const {
        return {static_cast<int>(px / TILE_SIZE), static_cast<int>(py / TILE_SIZE)};
    }

    Point targetFor(const Map& map, Point pacTile, int pacDirX, int pacDirY,
                    Point blinkyTile, GhostMode mode) const {
        if (mode == GhostMode::Scatter) return scatterCorner;
        switch (kind) {
            case GhostKind::Blinky:
                return pacTile;
            case GhostKind::Pinky: {
                Point t{pacTile.x + pacDirX * 4, pacTile.y + pacDirY * 4};
                if (!map.inBounds(t.x, t.y) || map.isWall(t.x, t.y)) return pacTile;
                return t;
            }
            case GhostKind::Inky: {
                Point pivot{pacTile.x + pacDirX * 2, pacTile.y + pacDirY * 2};
                Point t{pivot.x + (pivot.x - blinkyTile.x), pivot.y + (pivot.y - blinkyTile.y)};
                if (!map.inBounds(t.x, t.y) || map.isWall(t.x, t.y)) return pacTile;
                return t;
            }
            case GhostKind::Clyde: {
                int dx = tile().x - pacTile.x;
                int dy = tile().y - pacTile.y;
                if (dx * dx + dy * dy > 64) return pacTile; // > 8 tiles away
                return scatterCorner;
            }
        }
        return pacTile;
    }

    void update(const Map& map, Point pacTile, int pacDirX, int pacDirY,
                Point blinkyTile, GhostMode mode) {
        if (!released) {
            releaseTimer -= 1.0f / 60.0f;
            if (releaseTimer <= 0.0f) released = true;
            else return;
        }
        Point g = tile();
        float cx = static_cast<float>(g.x * TILE_SIZE + TILE_SIZE / 2.0f);
        float cy = static_cast<float>(g.y * TILE_SIZE + TILE_SIZE / 2.0f);
        if (std::abs(px - cx) < speed && std::abs(py - cy) < speed) {
            Point target = targetFor(map, pacTile, pacDirX, pacDirY, blinkyTile, mode);
            Point next = PathFinder::nextStep(map, g, target);
            if (next == g) {
                dirX = 0; dirY = 0;
            } else {
                dirX = next.x - g.x;
                dirY = next.y - g.y;
                // Tunnel wrap: direction may jump across the map.
                if (dirX > 1) dirX = -1;
                if (dirX < -1) dirX = 1;
            }
        }
        float npx = px + static_cast<float>(dirX) * speed;
        float npy = py + static_cast<float>(dirY) * speed;
        int tx = static_cast<int>((npx + static_cast<float>(dirX) * (TILE_SIZE / 2.0f)) / TILE_SIZE);
        int ty = static_cast<int>((npy + static_cast<float>(dirY) * (TILE_SIZE / 2.0f)) / TILE_SIZE);
        if (tx >= 0 && tx < map.width && ty >= 0 && ty < map.height) {
            if (!map.isWall(tx, ty)) { px = npx; py = npy; }
        }
        if (px < 0) px = static_cast<float>(map.width * TILE_SIZE - 1);
        if (px >= static_cast<float>(map.width * TILE_SIZE)) px = 0;
    }

private:
    float releaseDelay_ = 0.0f;
};

class Game {
public:
    explicit Game(const std::string& mapPath) {
        if (!mapPath.empty()) {
            if (auto loaded = Map::loadFromFile(mapPath)) {
                map_ = *loaded;
            } else {
                map_ = Map::builtin();
            }
        } else {
            map_ = Map::builtin();
        }
        initialTiles_ = map_.tiles;

        window_ = new sf::RenderWindow(
            sf::VideoMode({static_cast<unsigned int>(map_.width * TILE_SIZE),
                           static_cast<unsigned int>(map_.height * TILE_SIZE)}),
            "Pac-Man UCRT64");
        window_->setFramerateLimit(60);

        ghosts_.emplace_back(GhostKind::Blinky, sf::Color::Red,
                             Point{map_.width - 2, 0}, 0.0f);
        ghosts_.emplace_back(GhostKind::Pinky, sf::Color(255, 183, 222),
                             Point{1, 0}, 2.0f);
        ghosts_.emplace_back(GhostKind::Inky, sf::Color::Cyan,
                             Point{map_.width - 2, map_.height - 1}, 4.0f);
        ghosts_.emplace_back(GhostKind::Clyde, sf::Color(255, 183, 0),
                             Point{1, map_.height - 1}, 6.0f);

        pacmanShape_ = new sf::CircleShape(TILE_SIZE / 2.5f);
        pacmanShape_->setFillColor(sf::Color::Yellow);
        pacmanShape_->setOrigin({pacmanShape_->getRadius(), pacmanShape_->getRadius()});

        wall_ = new sf::RectangleShape(sf::Vector2f(TILE_SIZE - 1.0f, TILE_SIZE - 1.0f));
        wall_->setFillColor(sf::Color::Blue);
        dot_ = new sf::CircleShape(3.0f);
        dot_->setFillColor(sf::Color(255, 183, 174));

        for (auto& g : ghosts_) {
            auto* body = new sf::CircleShape(TILE_SIZE / 2.5f);
            body->setFillColor(g.color);
            body->setOrigin({body->getRadius(), body->getRadius()});
            ghostBodies_.push_back(body);
            auto* eyeL = new sf::CircleShape(3.0f);
            eyeL->setFillColor(sf::Color::White);
            auto* eyeR = new sf::CircleShape(3.0f);
            eyeR->setFillColor(sf::Color::White);
            ghostEyeL_.push_back(eyeL);
            ghostEyeR_.push_back(eyeR);
        }

        resetLevel();
        resetPositions();
    }

    ~Game() {
        delete window_;
        delete pacmanShape_;
        delete wall_;
        delete dot_;
        for (auto* s : ghostBodies_) delete s;
        for (auto* s : ghostEyeL_) delete s;
        for (auto* s : ghostEyeR_) delete s;
    }

    const std::string& mapSource() const { return map_.source; }

    void run() {
        while (window_->isOpen()) {
            while (const std::optional event = window_->pollEvent()) {
                if (event->is<sf::Event::Closed>()) window_->close();
            }

            bool pNow = sf::Keyboard::isKeyPressed(sf::Keyboard::Key::P);
            if (pNow && !pWasPressed_) paused_ = !paused_;
            pWasPressed_ = pNow;

            bool rNow = sf::Keyboard::isKeyPressed(sf::Keyboard::Key::R);
            if (rNow && !rWasPressed_) {
                resetLevel();
                resetPositions();
                score_ = 0;
                lives_ = 3;
                gameOver_ = false;
                paused_ = false;
            }
            rWasPressed_ = rNow;

            if (!paused_ && !gameOver_) {
                updatePac();
                updateGhosts();
                checkCollisions();
            }

            std::string title = "Pac-Man UCRT64 | Score: " + std::to_string(score_) +
                                " | Dots: " + std::to_string(dotsLeft_) +
                                " | Lives: " + std::to_string(lives_);
            if (paused_) title += " | PAUSED";
            if (gameOver_) title += " | GAME OVER (R to restart)";
            window_->setTitle(sf::String(title));

            render();
        }
    }

private:
    void countDots() {
        dotsLeft_ = 0;
        for (int y = 0; y < map_.height; ++y)
            for (int x = 0; x < map_.width; ++x)
                if (map_.at(x, y) == 0) ++dotsLeft_;
    }

    void resetLevel() {
        // Restore dots from the pristine builtin template when using builtin map,
        // otherwise restore from current map snapshot taken at load time.
        map_.tiles = initialTiles_;
        countDots();
    }

    void resetPositions() {
        px_ = static_cast<float>(map_.pacSpawn.x * TILE_SIZE + TILE_SIZE / 2.0f);
        py_ = static_cast<float>(map_.pacSpawn.y * TILE_SIZE + TILE_SIZE / 2.0f);
        dirX_ = 0; dirY_ = 0;
        nextDirX_ = 0; nextDirY_ = 0;
        for (size_t i = 0; i < ghosts_.size(); ++i) {
            Point s = (i < map_.ghostSpawns.size()) ? map_.ghostSpawns[i] : Point{map_.width / 2, map_.height / 2};
            ghosts_[i].reset(s);
        }
        modeTimer_ = 0.0f;
        chaseMode_ = false;
    }

    void updatePac() {
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Left))  { nextDirX_ = -1; nextDirY_ = 0; }
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Right)) { nextDirX_ = 1;  nextDirY_ = 0; }
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Up))    { nextDirX_ = 0;  nextDirY_ = -1; }
        if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Down))  { nextDirX_ = 0;  nextDirY_ = 1; }

        int currentTileX = static_cast<int>(px_ / TILE_SIZE);
        int currentTileY = static_cast<int>(py_ / TILE_SIZE);

        if (std::fmod(px_, TILE_SIZE) - TILE_SIZE / 2.0f < speed_ &&
            std::fmod(py_, TILE_SIZE) - TILE_SIZE / 2.0f < speed_) {
            int nextX = currentTileX + nextDirX_;
            int nextY = currentTileY + nextDirY_;
            if (nextX >= 0 && nextX < map_.width && nextY >= 0 && nextY < map_.height && map_.at(nextX, nextY) != 1) {
                dirX_ = nextDirX_;
                dirY_ = nextDirY_;
            }
        }

        float nextPx = px_ + static_cast<float>(dirX_) * speed_;
        float nextPy = py_ + static_cast<float>(dirY_) * speed_;

        int testTileX = static_cast<int>((nextPx + static_cast<float>(dirX_) * (TILE_SIZE / 2.0f)) / TILE_SIZE);
        int testTileY = static_cast<int>((nextPy + static_cast<float>(dirY_) * (TILE_SIZE / 2.0f)) / TILE_SIZE);

        if (testTileX >= 0 && testTileX < map_.width && testTileY >= 0 && testTileY < map_.height) {
            if (map_.at(testTileX, testTileY) != 1) {
                px_ = nextPx;
                py_ = nextPy;
            }
        }

        if (px_ < 0) px_ = static_cast<float>(map_.width * TILE_SIZE - 1);
        if (px_ >= static_cast<float>(map_.width * TILE_SIZE)) px_ = 0;

        int eatX = static_cast<int>(px_ / TILE_SIZE);
        int eatY = static_cast<int>(py_ / TILE_SIZE);
        if (eatX >= 0 && eatX < map_.width && eatY >= 0 && eatY < map_.height && map_.at(eatX, eatY) == 0) {
            map_.set(eatX, eatY, 2); // dot eaten
            ++score_;
            --dotsLeft_;
            sounds_.playWaka();
            if (dotsLeft_ <= 0) {
                sounds_.playWin();
                resetLevel();
                resetPositions();
            }
        }
    }

    void updateGhosts() {
        modeTimer_ += 1.0f / 60.0f;
        if (modeTimer_ >= 7.0f) {
            modeTimer_ = 0.0f;
            chaseMode_ = !chaseMode_;
        }
        GhostMode mode = chaseMode_ ? GhostMode::Chase : GhostMode::Scatter;
        Point pacTile{static_cast<int>(px_ / TILE_SIZE), static_cast<int>(py_ / TILE_SIZE)};
        Point blinkyTile = ghosts_.empty() ? pacTile : ghosts_[0].tile();
        for (auto& g : ghosts_) {
            g.update(map_, pacTile, dirX_, dirY_, blinkyTile, mode);
        }
    }

    void checkCollisions() {
        for (auto& g : ghosts_) {
            if (!g.released) continue;
            float dx = g.px - px_;
            float dy = g.py - py_;
            if (dx * dx + dy * dy < static_cast<float>(TILE_SIZE) * 0.6f * static_cast<float>(TILE_SIZE) * 0.6f) {
                sounds_.playDeath();
                --lives_;
                if (lives_ <= 0) {
                    gameOver_ = true;
                } else {
                    resetPositions();
                }
                break;
            }
        }
    }

    void render() {
        window_->clear(sf::Color::Black);
        for (int y = 0; y < map_.height; ++y) {
            for (int x = 0; x < map_.width; ++x) {
                int v = map_.at(x, y);
                if (v == 1) {
                    wall_->setPosition({static_cast<float>(x * TILE_SIZE), static_cast<float>(y * TILE_SIZE)});
                    window_->draw(*wall_);
                } else if (v == 0) {
                    dot_->setPosition({static_cast<float>(x * TILE_SIZE + TILE_SIZE / 2.0f - 3.0f),
                                       static_cast<float>(y * TILE_SIZE + TILE_SIZE / 2.0f - 3.0f)});
                    window_->draw(*dot_);
                }
            }
        }
        for (size_t i = 0; i < ghosts_.size(); ++i) {
            auto& g = ghosts_[i];
            ghostBodies_[i]->setPosition({g.px, g.py});
            window_->draw(*ghostBodies_[i]);
            float ex = static_cast<float>(g.dirX) * 3.0f;
            float ey = static_cast<float>(g.dirY) * 3.0f;
            ghostEyeL_[i]->setPosition({g.px - 4.0f + ex, g.py - 3.0f + ey});
            ghostEyeR_[i]->setPosition({g.px + 1.0f + ex, g.py - 3.0f + ey});
            window_->draw(*ghostEyeL_[i]);
            window_->draw(*ghostEyeR_[i]);
        }
        pacmanShape_->setPosition({px_, py_});
        window_->draw(*pacmanShape_);
        window_->display();
    }

    Map map_;
    std::vector<int> initialTiles_;
    sf::RenderWindow* window_ = nullptr;
    float px_ = 0, py_ = 0;
    float speed_ = 2.0f;
    int dirX_ = 0, dirY_ = 0;
    int nextDirX_ = 0, nextDirY_ = 0;
    int score_ = 0;
    int dotsLeft_ = 0;
    int lives_ = 3;
    bool paused_ = false;
    bool gameOver_ = false;
    bool pWasPressed_ = false;
    bool rWasPressed_ = false;
    float modeTimer_ = 0.0f;
    bool chaseMode_ = false;
    std::vector<Ghost> ghosts_;
    SoundSynth sounds_;
    sf::CircleShape* pacmanShape_ = nullptr;
    sf::RectangleShape* wall_ = nullptr;
    sf::CircleShape* dot_ = nullptr;
    std::vector<sf::CircleShape*> ghostBodies_;
    std::vector<sf::CircleShape*> ghostEyeL_;
    std::vector<sf::CircleShape*> ghostEyeR_;
};

} // namespace pacman
