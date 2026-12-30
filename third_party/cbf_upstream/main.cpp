#include "Geode/loader/Log.hpp"
#include "includes.hpp"

#include <Geode/binding/GJKeybindManager.hpp>
#include <limits>
#include <math.h>

#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/EndLevelLayer.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <tulip/TulipHook.hpp>

#ifdef BMI_EMBEDDED_CBF
#include "physics/cbf_adapter.hpp"
#endif

extern bool midStep;

constexpr double SMALLEST_FLOAT = std::numeric_limits<float>::min();

constexpr PlayerButtonCommand EMPTY_INPUT = PlayerButtonCommand {
    .m_button = PlayerButton::Jump,
    .m_isPush = false,
    .m_isPlayer2 = false,
    .m_timestamp = 0
};
constexpr Step EMPTY_STEP = Step {
    .input = EMPTY_INPUT,
    .deltaFactor = 1.0,
    .endStep = true,
};

std::vector<struct PlayerButtonCommand> inputVector;
std::deque<struct Step> stepQueue;

bool softToggle;
bool enableRightClick;

PlayerButtonCommand nextInput = EMPTY_INPUT;

TimestampType lastFrameTime;
TimestampType currentFrameTime;

bool firstFrame = true;
bool skipUpdate = true;
bool linuxNative = false;

std::array<std::unordered_set<size_t>, 6> inputBinds;
std::unordered_set<uint16_t> heldInputs;

void buildStepQueue(int stepCount, double modifiedDelta = 0.0, float timewarp = 1.0f) {
    PlayLayer* playLayer = PlayLayer::get();
    nextInput = EMPTY_INPUT;

    #ifdef GEODE_IS_WINDOWS
    if (linuxNative) linuxCheckInputs();
    #endif

    #ifdef GEODE_IS_ANDROID
    static double androidFactor = []() {
        VersionInfo ver = geode::Loader::get()->getVersion();
        if (ver.getMajor() == 5 && ver.getMinor() <= 3) return 1000.0;
        else return 1.0;
    }();
    #endif

    skipUpdate = false;
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
    if (bmi::physics::cbf_adapter::tryBuildAndroidStepQueue(
        playLayer, stepCount, modifiedDelta, timewarp, currentFrameTime,
        lastFrameTime, firstFrame, skipUpdate, inputVector, stepQueue
    )) {
        return;
    }
#endif
    if (firstFrame) {
        skipUpdate = true;
        firstFrame = false;
        lastFrameTime = currentFrameTime;
        inputVector.clear();
        return;
    }

    if (!linuxNative) inputVector.insert(inputVector.end(), playLayer->m_queuedButtons.begin(), playLayer->m_queuedButtons.end());
    playLayer->m_queuedButtons.clear();

    TimestampType deltaTime = currentFrameTime - lastFrameTime;
    TimestampType stepDelta = deltaTime / stepCount;

    int inputIdx = 0;
    for (int i = 0; i < stepCount; i++) {
        double elapsedTime = 0.0;
        while (inputIdx < inputVector.size()) {
            PlayerButtonCommand input = inputVector[inputIdx];
            GEODE_ANDROID(input.m_timestamp /= androidFactor;)

            if (input.m_timestamp - lastFrameTime < stepDelta * (i + 1)) {
                double inputTime = fmod((input.m_timestamp - lastFrameTime), stepDelta) / stepDelta;
                stepQueue.emplace_back(Step{ input, std::clamp(inputTime - elapsedTime, SMALLEST_FLOAT, 1.0), false });
                elapsedTime = inputTime;
                inputIdx++;
            }
            else break;
        }

        stepQueue.emplace_back(Step{ EMPTY_INPUT, std::max(SMALLEST_FLOAT, 1.0 - elapsedTime), true });
    }

    lastFrameTime = currentFrameTime;
    inputVector.erase(inputVector.begin(), inputVector.begin() + inputIdx);
}

Step popStepQueue() {
    if (stepQueue.empty()) return EMPTY_STEP;

    Step front = stepQueue.front();

    if (nextInput.m_timestamp != 0) {
        PlayLayer* playLayer = PlayLayer::get();
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        auto _bmiGuard = bmi::physics::cbf_adapter::beforeHandleButton(playLayer, midStep);
#endif
        playLayer->handleButton(nextInput.m_isPush, (int)nextInput.m_button, !nextInput.m_isPlayer2);
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        bmi::physics::cbf_adapter::afterHandleButton(_bmiGuard);
#endif
    }

    nextInput = front.input;
    stepQueue.pop_front();

    return front;
}

void decomp_resetCollisionLog(PlayerObject* p) {
    p->m_collisionLogTop->removeAllObjects();
    p->m_collisionLogBottom->removeAllObjects();
    p->m_collisionLogLeft->removeAllObjects();
    p->m_collisionLogRight->removeAllObjects();
    p->m_lastCollisionLeft = -1;
    p->m_lastCollisionRight = -1;
    p->m_lastCollisionBottom = -1;
    p->m_lastCollisionTop = -1;
}

double averageDelta = 0.0;

bool physicsBypass = false;
bool legacyBypass = false;

int calculateStepCount(double delta, float timewarp, bool forceVanilla) {
    if (!physicsBypass || forceVanilla) {
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        return bmi::physics::cbf_adapter::calculateVanillaStepCount(delta, timewarp, forceVanilla);
#else
        return std::round(std::max(1.0, ((delta * 60.0) / std::min(1.0f, timewarp)) * 4.0));
#endif
    }
    else if (legacyBypass) {
        return std::round(std::max(4.0, delta * 240.0) / std::min(1.0f, timewarp));
    }
    else {
        double animationInterval = CCDirector::sharedDirector()->getAnimationInterval();
        averageDelta = (0.05 * delta) + (0.95 * averageDelta);
        if (averageDelta > animationInterval * 10) averageDelta = animationInterval * 10;

        bool laggingOneFrame = animationInterval < delta - (1.0 / 240.0);
        bool laggingManyFrames = averageDelta - animationInterval > 0.0005;

        if (!laggingOneFrame && !laggingManyFrames) {
            return std::round(std::ceil((animationInterval * 240.0) - 0.0001) / std::min(1.0f, timewarp));
        }
        else if (!laggingOneFrame) {
            return std::round(std::ceil(averageDelta * 240.0) / std::min(1.0f, timewarp));
        }
        else {
            return std::round(std::ceil(delta * 240.0) / std::min(1.0f, timewarp));
        }
    }
}

bool safeMode = false;

class $modify(PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        bool result = PlayLayer::init(level, dontCreateObjects);
        if (!softToggle) {
            this->m_clickBetweenSteps = false;
            this->m_clickOnSteps = false;
        }
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        firstFrame = true;
        skipUpdate = true;
        nextInput = EMPTY_INPUT;
        stepQueue.clear();
        inputVector.clear();
        bmi::physics::cbf_adapter::onLevelReset();
#endif
        return result;
    }

    void levelComplete() {
        bool testMode = this->m_isTestMode;
        if (safeMode && !softToggle) this->m_isTestMode = true;

        PlayLayer::levelComplete();

        this->m_isTestMode = testMode;
    }

    void showNewBest(bool p0, int p1, int p2, bool p3, bool p4, bool p5) {
        if (!safeMode || softToggle) PlayLayer::showNewBest(p0, p1, p2, p3, p4, p5);
    }

    void resetLevel() {
        firstFrame = true;
        skipUpdate = true;
        nextInput = EMPTY_INPUT;
        stepQueue.clear();
        inputVector.clear();
        PlayLayer::resetLevel();
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        bmi::physics::cbf_adapter::onLevelReset();
#endif
    }
};

bool mouseFix = false;
bool precisionFix = false;

void onFrameStart() {
    PlayLayer* playLayer = PlayLayer::get();
    CCNode* par;

#ifdef GEODE_IS_ANDROID
    currentFrameTime = getCurrentTimestamp();
#else
    if (!precisionFix || linuxNative) currentFrameTime = getCurrentTimestamp();
#endif
    bool _bmiSkipped = false;

    if (softToggle
        || !playLayer
        || !(par = playLayer->getParent())
        || (par->getChildByType<PauseLayer>(0))
        || (playLayer->getChildByType<EndLevelLayer>(0)))
    {
        firstFrame = true;
        skipUpdate = true;
        nextInput = EMPTY_INPUT;
        stepQueue.clear();
        inputVector.clear();
        _bmiSkipped = true;
    } else {
        // Rescue any unexecuted inputs if the previous frame stepCount exceeded actual processCommands calls
        std::vector<PlayerButtonCommand> rescued;
        if (nextInput.m_timestamp != 0) {
            rescued.push_back(nextInput);
            nextInput = EMPTY_INPUT;
        }
        for (const auto& st : stepQueue) {
            if (st.input.m_timestamp != 0) {
                rescued.push_back(st.input);
            }
        }
        stepQueue.clear();
        if (!rescued.empty()) {
            inputVector.insert(inputVector.begin(), rescued.begin(), rescued.end());
        }
    }
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
    bmi::physics::cbf_adapter::onFrameStart(_bmiSkipped);
#endif
}

#include <Geode/modify/CCScheduler.hpp>
class $modify(CCScheduler) {
    static void onModify(auto& self) {
        if (!self.setHookPriority("cocos2d::CCScheduler::update", Priority::First)) {
            geode::log::warn("BMI: failed to set Priority::First on cocos2d::CCScheduler::update");
        }
    }

    void update(float dt) {
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        bmi::physics::cbf_adapter::onSchedulerUpdate(dt);
#endif
        onFrameStart();
        CCScheduler::update(dt);
    }
};

int stepCount = 0;
bool clickOnSteps = false;

class $modify(GJBaseGameLayer) {
    static void onModify(auto& self) {
        (void) self.setHookPriority("GJBaseGameLayer::getModifiedDelta", Priority::VeryEarly);
        (void) self.setHookPriority("GJBaseGameLayer::update", Priority::First);
    }

    double calculateSteps(double modifiedDelta, float rawGameDelta = 0.0f) {
        PlayLayer* pl = PlayLayer::get();
        if (pl) {
            const float timewarp = pl->m_gameState.m_timeWarp;
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
            bmi::physics::cbf_adapter::onCalculateSteps(pl, rawGameDelta, modifiedDelta, timewarp, softToggle);
#endif
            if (physicsBypass) {
                if (softToggle) modifiedDelta = CCDirector::sharedDirector()->getActualDeltaTime() * timewarp;
                else if (!firstFrame) modifiedDelta = (currentFrameTime - lastFrameTime) * timewarp;
            }

            stepCount = calculateStepCount(modifiedDelta, timewarp, false);

            if (pl->m_playerDied || GameManager::sharedState()->getEditorLayer() || softToggle) {
                skipUpdate = true;
                firstFrame = true;
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
                bmi::physics::cbf_adapter::onLevelReset();
#endif
            }
            else if (modifiedDelta > 0.0) buildStepQueue(stepCount, modifiedDelta, timewarp);
            else skipUpdate = true;
        }
        else if (physicsBypass) stepCount = calculateStepCount(modifiedDelta, this->m_gameState.m_timeWarp, true);

        return modifiedDelta;
    }

    void processCommands(float p0, bool p1, bool p2) {
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        bmi::physics::cbf_adapter::onProcessCommands();
#endif
        if (clickOnSteps && !stepQueue.empty()) {
            Step step;
            do step = popStepQueue(); while (!stepQueue.empty() && !step.endStep);
        }
        GJBaseGameLayer::processCommands(p0, p1, p2);
    }

    void update(float dt) {
#if defined(GEODE_IS_ANDROID) && defined(BMI_EMBEDDED_CBF)
        bmi::physics::cbf_adapter::onGameUpdate(this, dt);
#endif
        GJBaseGameLayer::update(dt);
    }

    double getModifiedDelta(float delta) {
        return calculateSteps(GJBaseGameLayer::getModifiedDelta(delta), delta);
    }
};

CCPoint p1Pos = { 0.f, 0.f };
CCPoint p2Pos = { 0.f, 0.f };

float rotationDelta = 0.0f;
bool inputThisStep = false;
bool p1Split = false;
bool p2Split = false;
bool midStep = false;

class $modify(PlayerObject) {
    void update(float stepDelta) {
        PlayLayer* pl = PlayLayer::get();

        if (pl && this != pl->m_player1 || midStep) {
            if (midStep || !inputThisStep || this != pl->m_player2) PlayerObject::update(stepDelta);
            return;
        }

        inputThisStep = stepQueue.empty() ? false : !stepQueue.front().endStep;
        if (!stepQueue.empty() && !inputThisStep && !clickOnSteps) stepQueue.pop_front();

        if (skipUpdate
            || !pl
            || !inputThisStep
            || clickOnSteps)
        {
            p1Split = false;
            p2Split = false;
            inputThisStep = false;
            PlayerObject::update(stepDelta);
            return;
        }

        bool clickThisStep = false;
        bool releaseThisStep = false;
        for (Step step : stepQueue) {
            if (step.endStep) break;
            step.input.m_isPush ? clickThisStep = true : releaseThisStep = true;
        }

        PlayerObject* p2 = pl->m_player2;
        bool isDual = pl->m_gameState.m_isDualMode;
        bool p1StartedOnGround = this->m_isOnGround;
        bool p2StartedOnGround = p2->m_isOnGround;
        p1Pos = PlayerObject::getPosition();
        p2Pos = p2->getPosition();

        bool p1NotBuffering = p1StartedOnGround
            || this->m_isDashing
            || (this->m_isDart || this->m_isBird || this->m_isShip || this->m_isSwing)
            || (this->m_isRobot && releaseThisStep)
            || (this->m_touchingRings->count() && clickThisStep)
            || (isDual && p2->m_touchingRings->count() && clickThisStep);

        bool p2NotBuffering = p2StartedOnGround
            || p2->m_isDashing
            || (p2->m_isDart || p2->m_isBird || p2->m_isShip || p2->m_isSwing)
            || (p2->m_isRobot && releaseThisStep)
            || (p2->m_touchingRings->count() && clickThisStep)
            || (isDual && this->m_touchingRings->count() && clickThisStep);

        p1Split = p1NotBuffering;
        p2Split = p2NotBuffering && isDual;

        Step step;
        bool firstLoop = true;
        midStep = true;

        do {
            step = popStepQueue();
            const float substepDelta = stepDelta * step.deltaFactor;
            rotationDelta = substepDelta;

            if (p1Split) {
                PlayerObject::update(substepDelta);
                if (!step.endStep) {
                    if (firstLoop && ((this->m_yVelocity < 0) ^ this->m_isUpsideDown)) this->m_isOnGround = p1StartedOnGround;
                    if (!this->m_isOnSlope || this->m_isDart) pl->checkCollisions(this, 0.0f, true);
                    else pl->checkCollisions(this, stepDelta, true);
                    PlayerObject::updateRotation(substepDelta);
                    decomp_resetCollisionLog(this);
                }
            }
            else if (step.endStep) PlayerObject::update(stepDelta);

            if (p2Split) {
                p2->update(substepDelta);
                if (!step.endStep) {
                    if (firstLoop && ((p2->m_yVelocity < 0) ^ p2->m_isUpsideDown)) p2->m_isOnGround = p2StartedOnGround;
                    if (!p2->m_isOnSlope || p2->m_isDart) pl->checkCollisions(p2, 0.0f, true);
                    else pl->checkCollisions(p2, stepDelta, true);
                    p2->updateRotation(substepDelta);
                    decomp_resetCollisionLog(p2);
                }
            }
            else if (step.endStep) p2->update(stepDelta);

            firstLoop = false;
        } while (!step.endStep);

        midStep = false;
    }

    void updateRotation(float t) {
        PlayLayer* pl = PlayLayer::get();

        if (pl && this == pl->m_player1 && p1Split && !midStep) {
            PlayerObject::updateRotation(rotationDelta);
            this->m_lastPosition = p1Pos;
        }
        else if (pl && this == pl->m_player2 && p2Split && !midStep) {
            PlayerObject::updateRotation(rotationDelta);
            this->m_lastPosition = p2Pos;
        }
        else PlayerObject::updateRotation(t);

        if (physicsBypass && pl && !midStep) {
            pl->m_gameState.m_currentProgress = static_cast<int>(pl->m_gameState.m_levelTime * 240.0);
        }
    }
};

class $modify(EndLevelLayer) {
    void customSetup() {
        EndLevelLayer::customSetup();

        if (!softToggle || physicsBypass) {
            std::string text;

            if ((softToggle || clickOnSteps) && physicsBypass) text = "PB";
            else if (physicsBypass) text = "CBF+PB";
            else if (!clickOnSteps && !softToggle) text = "CBF";
            else return;

            cocos2d::CCSize size = cocos2d::CCDirector::sharedDirector()->getWinSize();
            CCLabelBMFont* indicator = CCLabelBMFont::create(text.c_str(), "bigFont.fnt");

            indicator->setPosition({ size.width, size.height });
            indicator->setAnchorPoint({ 1.0f, 1.0f });
            indicator->setOpacity(30);
            indicator->setScale(0.2f);

            this->addChild(indicator);
        }
    }
};

class $modify(GJGameLevel) {
    void savePercentage(int percent, bool p1, int clicks, int attempts, bool valid) {
        valid = (
            softToggle && !physicsBypass
            || clickOnSteps && !physicsBypass
            || this->m_stars == 0
        );

        if (!safeMode || softToggle) GJGameLevel::savePercentage(percent, p1, clicks, attempts, valid);
    }
};

void toggleMod(bool disable) {
    softToggle = disable;

    PlayLayer* pl = PlayLayer::get();
    if (pl) {
        if (!softToggle) {
            pl->m_clickBetweenSteps = false;
            pl->m_clickOnSteps = false;
        }
        else {
            GameManager* gm = GameManager::get();
            pl->m_clickBetweenSteps = gm->getGameVariable("0177");
            pl->m_clickOnSteps = gm->getGameVariable("0176");
        }
    }
}

#ifdef BMI_EMBEDDED_CBF
namespace bmi::physics::cbf_adapter {
void applyUpstreamSettings(bool cbfEnabled, bool cos, bool sm, bool /*pf*/) {
    toggleMod(!cbfEnabled);
    clickOnSteps = cos;
    safeMode = sm;
}
} // namespace bmi::physics::cbf_adapter
#endif
