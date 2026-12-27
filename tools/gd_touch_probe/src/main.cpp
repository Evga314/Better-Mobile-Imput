#include <Geode/Geode.hpp>
#include <Geode/binding/HardStreak.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/HardStreak.hpp>

#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string>
#include <unistd.h>
#include <vector>

using namespace geode::prelude;

namespace {

double nowMonoSec() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

struct QueuedStamp {
    double tQueue = 0.0;
    double rawTs  = 0.0;
    bool   push   = false;
};

struct ProbeEvent {
    int    seq    = 0;
    int    push   = 0;
    double tQueue = -1.0;
    double rawTs  = -1.0;
    double tExec  = 0.0;
    float  px     = 0.f;
    float  py     = 0.f;
};

struct ProbeTrailPoint {
    int    seq  = 0;
    double tAdd = 0.0;
    float  x    = 0.f;
    float  y    = 0.f;
};

struct ProbeFrame {
    double tFrame   = 0.0;
    double dtRealMs = 0.0;
    float  px       = 0.f;
    float  py       = 0.f;
};

class TouchProbeRecorder {
public:
    static TouchProbeRecorder& get() {
        static TouchProbeRecorder inst;
        return inst;
    }

    void pollArmFlag() {
        double now = nowMonoSec();
        if (now - m_lastPollSec < 0.08) return;
        m_lastPollSec = now;

        ensurePaths();
        bool armed = (::access(m_armPath.c_str(), F_OK) == 0);
        if (armed && !m_active) {
            start();
        } else if (!armed && m_active) {
            stopAndFlush();
        }
    }

    bool isActive() const { return m_active; }

    void onQueueButton(int button, bool push, bool isPlayer2, double timestamp) {
        if (!m_active || button != static_cast<int>(PlayerButton::Jump) || isPlayer2) return;
        if (m_queued.size() >= 128) m_queued.pop_front();
        m_queued.push_back(QueuedStamp{ nowMonoSec(), timestamp, push });
    }

    void onHandleButton(GJBaseGameLayer* layer, bool down, int button, bool isPlayer1) {
        if (!m_active || button != static_cast<int>(PlayerButton::Jump) || !isPlayer1) return;
        if (m_events.size() >= 8192) return;

        double tQueue = -1.0;
        double rawTs  = -1.0;
        while (!m_queued.empty() && m_queued.front().push != down) {
            m_queued.pop_front();
        }
        if (!m_queued.empty()) {
            tQueue = m_queued.front().tQueue;
            rawTs  = m_queued.front().rawTs;
            m_queued.pop_front();
        }

        float px = 0.f;
        float py = 0.f;
        if (layer && layer->m_player1) {
            px = layer->m_player1->m_position.x;
            py = layer->m_player1->m_position.y;
        }

        m_events.push_back(ProbeEvent{
            static_cast<int>(m_events.size()),
            down ? 1 : 0,
            tQueue,
            rawTs,
            nowMonoSec(),
            px,
            py
        });
    }

    void onWaveTrailPoint(HardStreak* streak, cocos2d::CCPoint pt) {
        if (!m_active || !streak || m_trail.size() >= 16384) return;
        auto* pl = PlayLayer::get();
        if (!pl || !pl->m_player1 || pl->m_player1->m_waveTrail != streak) return;

        m_trail.push_back(ProbeTrailPoint{
            static_cast<int>(m_trail.size()),
            nowMonoSec(),
            pt.x,
            pt.y
        });
    }

    void onDrawScene() {
        pollArmFlag();
        if (!m_active || m_frames.size() >= 16384) return;

        double now = nowMonoSec();
        double dtMs = (m_prevFrameSec > 0.0) ? ((now - m_prevFrameSec) * 1000.0) : 0.0;
        m_prevFrameSec = now;

        float px = 0.f;
        float py = 0.f;
        if (auto* pl = PlayLayer::get()) {
            if (pl->m_player1) {
                px = pl->m_player1->m_position.x;
                py = pl->m_player1->m_position.y;
            }
        }
        m_frames.push_back(ProbeFrame{ now, dtMs, px, py });
    }

private:
    void ensurePaths() {
        if (!m_dirPath.empty()) return;
        auto dir = std::filesystem::path(Mod::get()->getConfigDir().string());
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        m_dirPath    = dir.string();
        m_armPath    = (dir / "probe.arm").string();
        m_donePath   = (dir / "probe.done").string();
        m_eventsPath = (dir / "probe_events.csv").string();
        m_trailPath  = (dir / "probe_trail.csv").string();
        m_framesPath = (dir / "probe_frames.csv").string();
    }

    void start() {
        m_active       = true;
        m_prevFrameSec = 0.0;
        m_queued.clear();
        m_events.clear();
        m_trail.clear();
        m_frames.clear();
        m_events.reserve(4096);
        m_trail.reserve(4096);
        m_frames.reserve(8192);
        std::error_code ec;
        std::filesystem::remove(m_donePath, ec);
        log::info("GDTouchProbe: recording started (read-only, events + HardStreak trail)");
    }

    void stopAndFlush() {
        m_active = false;
        m_queued.clear();

        {
            std::ofstream ofs(m_eventsPath);
            ofs << std::fixed << std::setprecision(9);
            ofs << "seq,push,t_queue,raw_ts,t_exec,px,py\n";
            for (auto const& e : m_events) {
                ofs << e.seq << ','
                    << e.push << ','
                    << e.tQueue << ','
                    << e.rawTs << ','
                    << e.tExec << ','
                    << std::setprecision(4) << e.px << ','
                    << e.py << std::setprecision(9) << '\n';
            }
        }

        {
            std::ofstream ofs(m_trailPath);
            ofs << std::fixed << std::setprecision(9);
            ofs << "seq,t_add,x,y\n";
            for (auto const& t : m_trail) {
                ofs << t.seq << ','
                    << t.tAdd << ','
                    << std::setprecision(4) << t.x << ','
                    << t.y << std::setprecision(9) << '\n';
            }
        }

        {
            std::ofstream ofs(m_framesPath);
            ofs << std::fixed << std::setprecision(9);
            ofs << "t_frame,dt_real_ms,px,py\n";
            for (auto const& f : m_frames) {
                ofs << f.tFrame << ','
                    << std::setprecision(4) << f.dtRealMs << ','
                    << f.px << ','
                    << f.py << std::setprecision(9) << '\n';
            }
        }

        {
            std::ofstream done(m_donePath);
            done << m_events.size() << "," << m_trail.size() << "," << m_frames.size() << "\n";
        }

        log::info("GDTouchProbe: flushed {} events, {} trail pts, {} frames",
            m_events.size(), m_trail.size(), m_frames.size());
    }

    bool   m_active       = false;
    double m_lastPollSec  = 0.0;
    double m_prevFrameSec = 0.0;

    std::string m_dirPath;
    std::string m_armPath;
    std::string m_donePath;
    std::string m_eventsPath;
    std::string m_trailPath;
    std::string m_framesPath;

    std::deque<QueuedStamp>      m_queued;
    std::vector<ProbeEvent>      m_events;
    std::vector<ProbeTrailPoint> m_trail;
    std::vector<ProbeFrame>      m_frames;
};

} // namespace

$on_mod(Loaded) {
    log::info("GD Touch Probe {} loaded (passive read-only benchmark recorder)", Mod::get()->getVersion().toVString());
}

class $modify(ProbeDirector, CCDirector) {
    void drawScene() {
        TouchProbeRecorder::get().onDrawScene();
        CCDirector::drawScene();
    }
};

class $modify(ProbeGameLayer, GJBaseGameLayer) {
    static void onModify(auto& self) {
        (void)self.setHookPriority("GJBaseGameLayer::queueButton", -5000);
        (void)self.setHookPriority("GJBaseGameLayer::handleButton", 5000);
    }

    void queueButton(int button, bool push, bool isPlayer2, double timestamp) {
        TouchProbeRecorder::get().onQueueButton(button, push, isPlayer2, timestamp);
        GJBaseGameLayer::queueButton(button, push, isPlayer2, timestamp);
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        TouchProbeRecorder::get().onHandleButton(this, down, button, isPlayer1);
    }
};

class $modify(ProbeHardStreak, HardStreak) {
    static void onModify(auto& self) {
        (void)self.setHookPriority("HardStreak::addPoint", 5000);
    }

    void addPoint(cocos2d::CCPoint point) {
        HardStreak::addPoint(point);
        TouchProbeRecorder::get().onWaveTrailPoint(this, point);
    }
};
