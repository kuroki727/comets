// comets.cpp — мерцающее звёздное небо с пролетающими кометами
// Звёзды стоят на месте и мерцают по синусоиде яркости.
// Кометы периодически появляются с края экрана и летят через всё небо
// с плавно затухающим хвостом.
//
// Сборка:  g++ -O2 -std=c++17 -o comets comets.cpp
// Запуск:  ./comets
//
// Управление:
//   q / Ctrl-C  — выход
//   c           — сменить цветовую тему
//   space       — пауза

#include <termios.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <vector>
#include <string>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <chrono>
#include <thread>
#include <csignal>
#include <algorithm>

struct Star {
    double x, y;
    double base;       // базовая яркость 0..1
    double amp;        // амплитуда мерцания
    double phase;
    double speed;
};

struct Comet {
    double x, y;
    double vx, vy;
    double age = 0;
    double max_age;
    double width;       // визуальная "толщина" — крупная комета шире
    double trail_len;
    bool alive = true;
};

struct Cell {
    char ch = ' ';
    int r = 0, g = 0, b = 0;
    bool set = false;
};

static struct termios orig_termios;
static bool running = true;

void restore_terminal() {
    tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
    printf("\x1b[?25h\x1b[0m\x1b[2J\x1b[H");
    fflush(stdout);
}

void handle_sigint(int) { running = false; }

void setup_terminal() {
    tcgetattr(STDIN_FILENO, &orig_termios);
    struct termios raw = orig_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);

    printf("\x1b[?25l\x1b[2J");
    fflush(stdout);
}

void get_term_size(int &w, int &h) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) {
        w = ws.ws_col; h = ws.ws_row;
    } else { w = 80; h = 24; }
}

struct Theme {
    const char *name;
    int sr, sg, sb;   // цвет звёзд (тёплый максимум мерцания)
    int cr, cg, cb;   // цвет ядра кометы
    int tr, tg, tb;   // цвет хвоста кометы (к чему затухает)
};

static std::vector<Theme> themes = {
    {"cyan-violet", 200, 220, 255,  255, 255, 255,  120,  60, 220},
    {"amber",       255, 210, 150,  255, 250, 220,  220,  90,  20},
    {"matrix",      150, 255, 160,  220, 255, 220,   20, 140,  40},
    {"sakura",      255, 200, 230,  255, 240, 250,  220,  60, 140},
    {"ice",         200, 235, 255,  255, 255, 255,   40, 130, 220},
};

static const char *star_glyphs = " .`'*+";

int clampi(double v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return (int)v;
}

int main() {
    signal(SIGINT, handle_sigint);
    setup_terminal();

    int W, H;
    get_term_size(W, H);

    std::mt19937 rng(std::chrono::steady_clock::now().time_since_epoch().count());
    std::uniform_real_distribution<double> u01(0.0, 1.0);

    auto make_stars = [&](int w, int h) {
        int n = std::max(40, (w * h) / 14);
        std::vector<Star> stars(n);
        for (auto &s : stars) {
            s.x = u01(rng) * w;
            s.y = u01(rng) * h;
            s.base = 0.15 + u01(rng) * 0.35;
            s.amp = 0.35 + u01(rng) * 0.5;
            s.phase = u01(rng) * 2 * M_PI;
            s.speed = 0.6 + u01(rng) * 1.8;
        }
        return stars;
    };

    std::vector<Star> stars = make_stars(W, H);
    std::vector<Comet> comets;

    size_t theme_idx = 0;
    bool paused = false;
    double t = 0;
    double next_comet_at = 1.5 + u01(rng) * 3.0;

    auto spawn_comet = [&](int w, int h) {
        Comet c;
        // старт за пределами экрана с одной из четырёх сторон,
        // летит примерно в сторону противоположного края с разбросом угла
        int side = rng() % 4; // 0=слева 1=справа 2=сверху 3=снизу
        double margin = std::max(w, h) * 0.15;
        double speed = (std::max(w, h)) * (0.35 + u01(rng) * 0.35); // клеток/сек

        double angle_jitter = (u01(rng) - 0.5) * 0.7; // рад

        switch (side) {
            case 0: // слева -> направо
                c.x = -margin; c.y = u01(rng) * h;
                c.vx = std::cos(angle_jitter) * speed;
                c.vy = std::sin(angle_jitter) * speed * 0.5;
                break;
            case 1: // справа -> налево
                c.x = w + margin; c.y = u01(rng) * h;
                c.vx = -std::cos(angle_jitter) * speed;
                c.vy = std::sin(angle_jitter) * speed * 0.5;
                break;
            case 2: // сверху -> вниз
                c.x = u01(rng) * w; c.y = -margin * 0.5;
                c.vx = std::sin(angle_jitter) * speed * 0.7;
                c.vy = std::cos(angle_jitter) * speed * 0.6;
                break;
            default: // снизу -> вверх
                c.x = u01(rng) * w; c.y = h + margin * 0.5;
                c.vx = std::sin(angle_jitter) * speed * 0.7;
                c.vy = -std::cos(angle_jitter) * speed * 0.6;
                break;
        }

        c.max_age = 6.0 + u01(rng) * 4.0;
        c.width = (u01(rng) < 0.3) ? (2.0 + u01(rng) * 1.5) : 1.0; // ~30% "больших" комет
        c.trail_len = 6.0 + c.width * 4.0 + u01(rng) * 4.0;
        comets.push_back(c);
    };

    std::vector<Cell> buf(W * H);
    std::string frame;
    frame.reserve(W * H * 20);

    auto last = std::chrono::steady_clock::now();

    while (running) {
        char c;
        while (read(STDIN_FILENO, &c, 1) > 0) {
            if (c == 'q' || c == 3) running = false;
            else if (c == 'c') theme_idx = (theme_idx + 1) % themes.size();
            else if (c == ' ') paused = !paused;
        }

        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        if (dt > 0.1) dt = 0.1;

        int nw, nh;
        get_term_size(nw, nh);
        if (nw != W || nh != H) {
            W = nw; H = nh;
            buf.assign(W * H, Cell{});
            stars = make_stars(W, H);
            comets.clear();
            printf("\x1b[2J");
        }

        for (auto &cell : buf) cell.set = false;
        const Theme &th = themes[theme_idx];

        if (!paused) {
            t += dt;

            // -- звёзды: мерцание --
            for (auto &s : stars) {
                double b = s.base + s.amp * (0.5 + 0.5 * std::sin(t * s.speed + s.phase));
                b = std::min(1.0, std::max(0.0, b));
                int idx = clampi(b * (strlen(star_glyphs) - 1), 0, (int)strlen(star_glyphs) - 1);
                if (idx == 0) continue;
                int px = (int)std::round(s.x), py = (int)std::round(s.y);
                if (px < 0 || px >= W || py < 0 || py >= H) continue;
                Cell &cell = buf[py * W + px];
                cell.ch = star_glyphs[idx];
                cell.r = (int)(th.sr * b);
                cell.g = (int)(th.sg * b);
                cell.b = (int)(th.sb * b);
                cell.set = true;
            }

            // -- кометы: спавн по таймеру --
            next_comet_at -= dt;
            if (next_comet_at <= 0) {
                spawn_comet(W, H);
                next_comet_at = 1.2 + u01(rng) * 2.8;
            }

            // -- кометы: движение и хвост --
            for (auto &cm : comets) {
                cm.age += dt;
                cm.x += cm.vx * dt;
                cm.y += cm.vy * dt;

                if (cm.age > cm.max_age ||
                    cm.x < -W * 0.6 || cm.x > W * 1.6 ||
                    cm.y < -H * 0.6 || cm.y > H * 1.6) {
                    cm.alive = false;
                    continue;
                }

                double speed = std::sqrt(cm.vx * cm.vx + cm.vy * cm.vy) + 1e-6;
                double dirx = cm.vx / speed, diry = cm.vy / speed;
                double perpx = -diry, perpy = dirx;

                int steps = (int)(cm.trail_len);
                for (int i = 0; i <= steps; ++i) {
                    double frac = (double)i / steps;             // 0 = голова, 1 = кончик хвоста
                    double tx = cm.x - dirx * cm.trail_len * frac * 0.9;
                    double ty = cm.y - diry * cm.trail_len * frac * 0.9 * 0.55; // сжатие по Y

                    double bright = std::pow(1.0 - frac, 1.6);

                    int wsteps = (int)std::round(cm.width);
                    for (int wi = -wsteps; wi <= wsteps; ++wi) {
                        if (wsteps == 0 && wi != 0) continue;
                        double wfrac = 1.0 - (double)std::abs(wi) / (wsteps + 1);
                        if (wsteps == 0) wfrac = 1.0;
                        double px_d = tx + perpx * wi * 0.6;
                        double py_d = ty + perpy * wi * 0.6 * 0.55;
                        int px = (int)std::round(px_d);
                        int py = (int)std::round(py_d);
                        if (px < 0 || px >= W || py < 0 || py >= H) continue;

                        double b2 = bright * wfrac;
                        if (b2 < 0.03) continue;

                        Cell &cell = buf[py * W + px];
                        // не затираем то, что ярче (например, голову хвостом другой кометы)
                        double cur_lum = cell.set ? (cell.r + cell.g + cell.b) : -1;
                        double new_r = th.tr + (th.cr - th.tr) * bright;
                        double new_g = th.tg + (th.cg - th.tg) * bright;
                        double new_b = th.tb + (th.cb - th.tb) * bright;
                        new_r *= wfrac; new_g *= wfrac; new_b *= wfrac;
                        double new_lum = new_r + new_g + new_b;
                        if (new_lum < cur_lum) continue;

                        const char *hg = " .:-=+*#%@";
                        int gi = clampi(b2 * (strlen(hg) - 1), 0, (int)strlen(hg) - 1);

                        cell.ch = hg[gi];
                        cell.r = clampi(new_r, 0, 255);
                        cell.g = clampi(new_g, 0, 255);
                        cell.b = clampi(new_b, 0, 255);
                        cell.set = true;
                    }
                }
            }
            comets.erase(std::remove_if(comets.begin(), comets.end(),
                         [](const Comet &cm) { return !cm.alive; }), comets.end());
        }

        // -- рендер --
        frame.clear();
        frame += "\x1b[H";
        int lr = -1, lg = -1, lb = -1;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                Cell &cell = buf[y * W + x];
                if (!cell.set) {
                    if (lr != 0 || lg != 0 || lb != 0) { frame += "\x1b[0m"; lr = lg = lb = 0; }
                    frame += ' ';
                } else {
                    if (cell.r != lr || cell.g != lg || cell.b != lb) {
                        char code[32];
                        snprintf(code, sizeof(code), "\x1b[38;2;%d;%d;%dm", cell.r, cell.g, cell.b);
                        frame += code;
                        lr = cell.r; lg = cell.g; lb = cell.b;
                    }
                    frame += cell.ch;
                }
            }
            if (y != H - 1) frame += "\r\n";
        }
        ssize_t _ = write(STDOUT_FILENO, frame.data(), frame.size());
        (void)_;

        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    restore_terminal();
    return 0;
}
