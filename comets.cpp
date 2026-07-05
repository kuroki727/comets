// comets.cpp — мерцающее звёздное небо с кометами, спутниками и ракетами
// Звёзды стоят на месте и мерцают по синусоиде яркости.
// Кометы периодически появляются с края экрана и летят через всё небо
// с плавно затухающим хвостом.
// Спутники — медленные мигающие точки без хвоста, летят почти по прямой.
// Ракеты — быстрее спутника, обычно взлетают снизу вверх по диагонали,
// с плотным коротким огненным хвостом.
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

struct Satellite {
    double x, y;
    double vx, vy;
    double age = 0;
    double max_age;
    double blink_phase;
    double blink_speed;
    bool alive = true;
};

struct Rocket {
    double x, y;
    double vx, vy;
    double age = 0;
    double max_age;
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
    int sr, sg, sb;     // цвет звёзд (тёплый максимум мерцания)
    int cr, cg, cb;     // цвет ядра кометы
    int tr, tg, tb;     // цвет хвоста кометы (к чему затухает)
    int satr, satg, satb; // цвет вспышки спутника
    int fr, fg, fb;     // цвет ядра пламени ракеты
    int ftr, ftg, ftb;  // цвет дыма/хвоста ракеты (к чему затухает)
};

static std::vector<Theme> themes = {
    {"cyan-violet", 200, 220, 255,  255, 255, 255,  120,  60, 220,  180, 220, 255,  255, 230, 160,  120,  40,  20},
    {"amber",       255, 210, 150,  255, 250, 220,  220,  90,  20,  255, 200, 120,  255, 240, 180,  140,  40,  10},
    {"matrix",      150, 255, 160,  220, 255, 220,   20, 140,  40,  200, 255, 200,  230, 255, 160,   60,  90,  30},
    {"sakura",      255, 200, 230,  255, 240, 250,  220,  60, 140,  255, 220, 240,  255, 210, 200,  150,  50,  60},
    {"ice",         200, 235, 255,  255, 255, 255,   40, 130, 220,  210, 240, 255,  255, 235, 210,   60,  90, 130},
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
    std::vector<Satellite> sats;
    std::vector<Rocket> rockets;

    size_t theme_idx = 0;
    bool paused = false;
    double t = 0;
    double next_comet_at = 1.5 + u01(rng) * 3.0;
    double next_sat_at = 3.0 + u01(rng) * 5.0;
    double next_rocket_at = 4.0 + u01(rng) * 6.0;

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

    // спутник: медленный, летит почти по прямой (низкий угол), без хвоста,
    // просто мигающая точка — как реальный ИСЗ/МКС на ночном небе
    auto spawn_satellite = [&](int w, int h) {
        Satellite s;
        bool from_left = u01(rng) < 0.5;
        double speed = w * (0.045 + u01(rng) * 0.03); // заметно медленнее комет
        double angle = (u01(rng) - 0.5) * 0.35;       // почти горизонтальная траектория

        s.y = h * (0.05 + u01(rng) * 0.6);
        if (from_left) {
            s.x = -3;
            s.vx = std::cos(angle) * speed;
            s.vy = std::sin(angle) * speed * 0.4;
        } else {
            s.x = w + 3;
            s.vx = -std::cos(angle) * speed;
            s.vy = std::sin(angle) * speed * 0.4;
        }

        s.max_age = (double)w / speed + 2.0;
        s.blink_phase = u01(rng) * 2 * M_PI;
        s.blink_speed = 1.5 + u01(rng) * 1.0;
        sats.push_back(s);
    };

    // ракета: быстрее спутника, но медленнее кометы, летит по диагонали
    // (обычно снизу вверх, как настоящий запуск) с коротким плотным
    // огненным хвостом
    auto spawn_rocket = [&](int w, int h) {
        Rocket r;
        double speed = std::max(w, h) * (0.22 + u01(rng) * 0.12);
        // почти всегда взлёт снизу-вверх под углом, изредка — пролёт сбоку
        if (u01(rng) < 0.75) {
            r.x = w * (0.15 + u01(rng) * 0.7);
            r.y = h + 2;
            double angle = -M_PI / 2 + (u01(rng) - 0.5) * 0.9; // вверх с разбросом
            r.vx = std::cos(angle) * speed;
            r.vy = std::sin(angle) * speed * 0.6;
        } else {
            bool from_left = u01(rng) < 0.5;
            double angle = (u01(rng) - 0.5) * 0.4;
            r.y = h * (0.1 + u01(rng) * 0.5);
            if (from_left) {
                r.x = -3;
                r.vx = std::cos(angle) * speed;
                r.vy = std::sin(angle) * speed * 0.5;
            } else {
                r.x = w + 3;
                r.vx = -std::cos(angle) * speed;
                r.vy = std::sin(angle) * speed * 0.5;
            }
        }
        r.max_age = 5.0 + u01(rng) * 3.0;
        r.trail_len = 5.0 + u01(rng) * 3.0;
        rockets.push_back(r);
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
            sats.clear();
            rockets.clear();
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

            // -- спутники: спавн по таймеру --
            next_sat_at -= dt;
            if (next_sat_at <= 0) {
                spawn_satellite(W, H);
                next_sat_at = 3.0 + u01(rng) * 6.0;
            }

            // -- спутники: движение и мигание, без хвоста --
            for (auto &s : sats) {
                s.age += dt;
                s.x += s.vx * dt;
                s.y += s.vy * dt;

                if (s.age > s.max_age || s.x < -5 || s.x > W + 5 || s.y < -5 || s.y > H + 5) {
                    s.alive = false;
                    continue;
                }

                double blink = 0.5 + 0.5 * std::sin(t * s.blink_speed * 2 * M_PI * 0.2 + s.blink_phase);
                double bright = (blink > 0.75) ? 1.0 : 0.25; // короткая яркая вспышка, остальное — тускло

                int px = (int)std::round(s.x), py = (int)std::round(s.y);
                if (px < 0 || px >= W || py < 0 || py >= H) continue;

                Cell &cell = buf[py * W + px];
                cell.ch = (bright > 0.9) ? 'o' : '.';
                cell.r = (int)(th.satr * bright);
                cell.g = (int)(th.satg * bright);
                cell.b = (int)(th.satb * bright);
                cell.set = true;
            }
            sats.erase(std::remove_if(sats.begin(), sats.end(),
                       [](const Satellite &s) { return !s.alive; }), sats.end());

            // -- ракеты: спавн по таймеру --
            next_rocket_at -= dt;
            if (next_rocket_at <= 0) {
                spawn_rocket(W, H);
                next_rocket_at = 5.0 + u01(rng) * 7.0;
            }

            // -- ракеты: движение, корпус + огненный хвост --
            for (auto &rk : rockets) {
                rk.age += dt;
                rk.x += rk.vx * dt;
                rk.y += rk.vy * dt;

                if (rk.age > rk.max_age ||
                    rk.x < -W * 0.5 || rk.x > W * 1.5 ||
                    rk.y < -H * 0.5 || rk.y > H * 1.5) {
                    rk.alive = false;
                    continue;
                }

                double speed = std::sqrt(rk.vx * rk.vx + rk.vy * rk.vy) + 1e-6;
                double dirx = rk.vx / speed, diry = rk.vy / speed;

                // глиф корпуса по направлению полёта
                char body;
                double adx = std::abs(dirx), ady = std::abs(diry);
                if (ady > adx * 2.0) body = '|';
                else if (adx > ady * 2.0) body = '-';
                else body = (dirx * diry > 0) ? '\\' : '/';

                int steps = (int)rk.trail_len;
                for (int i = 0; i <= steps; ++i) {
                    double frac = (double)i / steps;
                    double tx = rk.x - dirx * rk.trail_len * frac * 0.8;
                    double ty = rk.y - diry * rk.trail_len * frac * 0.8 * 0.55;

                    int px = (int)std::round(tx), py = (int)std::round(ty);
                    if (px < 0 || px >= W || py < 0 || py >= H) continue;

                    double bright = std::pow(1.0 - frac, 1.3);
                    // лёгкое мерцание пламени
                    bright *= 0.85 + 0.15 * std::sin(t * 14.0 + i * 1.7 + rk.x);

                    Cell &cell = buf[py * W + px];
                    double cur_lum = cell.set ? (cell.r + cell.g + cell.b) : -1;
                    double new_r = th.ftr + (th.fr - th.ftr) * bright;
                    double new_g = th.ftg + (th.fg - th.ftg) * bright;
                    double new_b = th.ftb + (th.fb - th.ftb) * bright;
                    double new_lum = new_r + new_g + new_b;
                    if (new_lum < cur_lum) continue;

                    if (i == 0) {
                        cell.ch = body; // сама ракета — яркий корпус
                    } else {
                        const char *fg = " .:-=+*#";
                        int gi = clampi(bright * (strlen(fg) - 1), 0, (int)strlen(fg) - 1);
                        cell.ch = fg[gi];
                    }
                    cell.r = clampi(new_r, 0, 255);
                    cell.g = clampi(new_g, 0, 255);
                    cell.b = clampi(new_b, 0, 255);
                    cell.set = true;
                }
            }
            rockets.erase(std::remove_if(rockets.begin(), rockets.end(),
                          [](const Rocket &rk) { return !rk.alive; }), rockets.end());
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
