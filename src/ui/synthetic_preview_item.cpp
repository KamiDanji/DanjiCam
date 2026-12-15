// Danji Cam — Synthetic camera & VFX preview item implementation.
#include "synthetic_preview_item.h"
#include "studio_view_model.h"

#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QRadialGradient>
#include <QSGSimpleTextureNode>

#include <algorithm>
#include <array>
#include <cmath>

namespace danji::ui {
namespace {

constexpr int kPreviewWidth  = 640;
constexpr int kPreviewHeight = 360;
#ifdef NDEBUG
constexpr int kSyntheticTickMs = 16;  // 60 Hz in Release
#else
constexpr int kSyntheticTickMs = 33;  // ~30 Hz in Debug to keep GUI thread snappy
#endif

float hashFloat(std::uint32_t v) noexcept {
    std::uint32_t state = v * 747796405U + 2891336453U;
    std::uint32_t word  = ((state >> ((state >> 28U) + 4U)) ^ state) * 277803737U;
    return static_cast<float>((word >> 22U) ^ word) / 4294967296.f;
}

float paramFloat(const vfx::ParamMap& params, std::string_view key, float fallback) noexcept {
    const auto it = params.find(key);
    if (it == params.end()) return fallback;
    if (const auto* f = std::get_if<float>(&it->second)) return *f;
    if (const auto* i = std::get_if<std::int32_t>(&it->second)) return static_cast<float>(*i);
    return fallback;
}

QColor paramColor(const vfx::ParamMap& params, std::string_view key, QColor fallback) {
    const auto it = params.find(key);
    if (it == params.end()) return fallback;
    if (const auto* c = std::get_if<std::array<float, 4>>(&it->second)) {
        return QColor::fromRgbF(std::clamp((*c)[0], 0.f, 1.f),
                                std::clamp((*c)[1], 0.f, 1.f),
                                std::clamp((*c)[2], 0.f, 1.f));
    }
    return fallback;
}

void drawAnimeHeart(QPainter& p, float cx, float cy, float radius, float angleRad,
                    const QColor& color, float alpha, float glowIntensity) {
    if (alpha <= 0.01f || radius <= 1.f) return;

    p.save();
    p.translate(cx, cy);
    p.rotate(angleRad * 57.29578f);

    // Outer anime bloom halo.
    const float glowRadius = radius * (1.85f + 0.35f * glowIntensity);
    QRadialGradient glow(0.0, 0.0, glowRadius);
    QColor g0 = color;
    g0.setAlphaF(std::clamp(alpha * 0.42f * glowIntensity, 0.f, 0.85f));
    QColor g1 = color;
    g1.setAlphaF(0.f);
    glow.setColorAt(0.0, g0);
    glow.setColorAt(0.5, QColor::fromRgbF(color.redF(), color.greenF(), color.blueF(),
                                          std::clamp(alpha * 0.14f * glowIntensity, 0.f, 0.5f)));
    glow.setColorAt(1.0, g1);
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(QPointF(0.0, 0.0), glowRadius, glowRadius);

    // Crisp vector heart silhouette.
    const double r = radius;
    QPainterPath path;
    path.moveTo(0.0, r * 0.72);
    path.cubicTo(-r * 1.15, r * 0.08, -r * 1.05, -r * 0.92, 0.0, -r * 0.32);
    path.cubicTo(r * 1.05, -r * 0.92, r * 1.15, r * 0.08, 0.0, r * 0.72);

    QColor fill = color;
    fill.setAlphaF(std::clamp(alpha, 0.f, 1.f));
    p.setBrush(fill);
    p.drawPath(path);

    // Glossy anime specular highlight on upper-left lobe.
    QColor spec(255, 245, 250);
    spec.setAlphaF(std::clamp(alpha * 0.78f, 0.f, 1.f));
    p.setBrush(spec);
    p.drawEllipse(QPointF(-r * 0.34, -r * 0.24), r * 0.22, r * 0.14);

    p.restore();
}

}  // namespace

SyntheticPreviewItem::SyntheticPreviewItem(QQuickItem* parent)
    : QQuickItem(parent),
      frameBuffer_(kPreviewWidth, kPreviewHeight, QImage::Format_RGBA8888_Premultiplied) {
    setFlag(ItemHasContents, true);
    hearts_.resize(96);

    clock_.start();
    fpsTimer_.start();
    tickTimer_.setInterval(kSyntheticTickMs);
    connect(&tickTimer_, &QTimer::timeout, this, &SyntheticPreviewItem::onTick);

    // Seed an initial gentle cluster so the very first frame looks alive.
    spawnBurst(26);
    renderSyntheticFrame();
    syncTimerState();
}

void SyntheticPreviewItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged || change == ItemSceneChange) {
        syncTimerState();
    }
}

void SyntheticPreviewItem::syncTimerState() {
    const bool shouldRun = isVisible() && window() != nullptr;
    if (shouldRun && !tickTimer_.isActive()) {
        clock_.restart();
        fpsTimer_.restart();
        framesInWindow_ = 0;
        tickTimer_.start();
    } else if (!shouldRun && tickTimer_.isActive()) {
        tickTimer_.stop();
    }
}

QObject* SyntheticPreviewItem::viewModel() const {
    return viewModel_;
}

void SyntheticPreviewItem::setViewModel(QObject* vm) {
    auto* typed = qobject_cast<StudioViewModel*>(vm);
    if (viewModel_ == typed) return;
    if (viewModel_ != nullptr) {
        disconnect(viewModel_, nullptr, this, nullptr);
    }
    viewModel_ = typed;
    if (viewModel_ != nullptr) {
        connect(viewModel_, &StudioViewModel::burstTriggered, this,
                [this](const QString&) { spawnBurst(32); });
    }
    emit viewModelChanged();
}

void SyntheticPreviewItem::spawnBurst(int count) {
    int spawned = 0;
    for (std::size_t i = 0; i < hearts_.size() && spawned < count; ++i) {
        auto& h = hearts_[i];
        const std::uint32_t seed =
            static_cast<std::uint32_t>(frameIndex_ * 997U + i * 131U + spawned * 37U);
        const float angle = (hashFloat(seed) - 0.5f) * 6.283185f;
        const float spd   = 0.08f + hashFloat(seed + 1U) * 0.22f;
        h.x        = 0.50f + std::cos(angle) * 0.03f;
        h.y        = 0.56f + std::sin(angle) * 0.03f;
        h.vx       = std::cos(angle) * spd;
        h.vy       = std::sin(angle) * spd * 0.7f - 0.16f;
        h.age      = hashFloat(seed + 2U) * 0.25f;
        h.life     = 1.6f + hashFloat(seed + 3U) * 1.8f;
        h.size     = 14.f + hashFloat(seed + 4U) * 18.f;
        h.phase    = hashFloat(seed + 5U) * 6.283185f;
        h.colorMix = hashFloat(seed + 6U);
        ++spawned;
    }
}

void SyntheticPreviewItem::onTick() {
    if (!isVisible() || window() == nullptr) {
        tickTimer_.stop();
        return;
    }

    const qint64 elapsedMs = clock_.restart();
    const float  dt = std::clamp(static_cast<float>(elapsedMs) / 1000.f, 0.004f, 0.05f);
    elapsedSec_ += dt;
    ++frameIndex_;
    ++framesInWindow_;

    // Step preview heart simulation.
    float emissionRate = 28.f;
    float riseSpeed    = 0.24f;
    float spread       = 0.42f;
    float swayAmp      = 0.06f;
    float sizeScale    = 1.0f;

    if (viewModel_ != nullptr) {
        for (const auto& layer : viewModel_->currentLayerStack().layers) {
            if (layer.enabled && layer.effectType == "danji.heart_particles") {
                emissionRate = paramFloat(layer.params, "emission_rate", 28.f);
                riseSpeed    = paramFloat(layer.params, "rise_speed", 0.24f);
                spread       = paramFloat(layer.params, "spread", 0.42f);
                swayAmp      = paramFloat(layer.params, "sway_amplitude", 0.06f);
                sizeScale    = paramFloat(layer.params, "heart_size", 0.036f) / 0.036f;
                break;
            }
        }
    }

    for (std::size_t i = 0; i < hearts_.size(); ++i) {
        auto& h = hearts_[i];
        if (h.life > 0.f) {
            h.age += dt;
            if (h.age >= h.life) {
                h.life = 0.f;
            } else {
                const float sway = std::sin(static_cast<float>(elapsedSec_) * 3.1f + h.phase) * swayAmp;
                h.x += (h.vx + sway) * dt;
                h.y += h.vy * dt;
                h.vx *= std::max(0.f, 1.f - 1.3f * dt);
                h.vy -= riseSpeed * 0.30f * dt;
            }
        }
        if (h.life <= 0.f && emissionRate > 0.f) {
            const std::uint32_t seed =
                static_cast<std::uint32_t>(frameIndex_ * 1973U + i * 9277U + 13U);
            const float prob = (emissionRate * dt) / static_cast<float>(hearts_.size());
            if (hashFloat(seed) < prob) {
                h.x        = 0.50f + (hashFloat(seed + 1U) - 0.5f) * spread;
                h.y        = 0.68f + (hashFloat(seed + 2U) - 0.5f) * 0.14f;
                h.vx       = (hashFloat(seed + 3U) - 0.5f) * 0.08f;
                h.vy       = -riseSpeed * (0.7f + 0.6f * hashFloat(seed + 4U));
                h.age      = 0.f;
                h.life     = 1.5f + hashFloat(seed + 5U) * 1.9f;
                h.size     = (14.f + hashFloat(seed + 6U) * 18.f) * sizeScale;
                h.phase    = hashFloat(seed + 7U) * 6.283185f;
                h.colorMix = hashFloat(seed + 8U);
            }
        }
    }

    QElapsedTimer renderTimer;
    renderTimer.start();
    renderSyntheticFrame();
    const double frameMs = static_cast<double>(renderTimer.nsecsElapsed()) / 1e6;

    if (fpsTimer_.elapsed() >= 500 && viewModel_ != nullptr) {
        const double fps =
            static_cast<double>(framesInWindow_) * 1000.0 / static_cast<double>(fpsTimer_.elapsed());
        viewModel_->updateTelemetry(fps, frameMs);
        framesInWindow_ = 0;
        fpsTimer_.restart();
    }

    frameDirty_ = true;
    update();
}

void SyntheticPreviewItem::renderSyntheticFrame() {
    const int w = frameBuffer_.width();
    const int h = frameBuffer_.height();

    QPainter p(&frameBuffer_);
    p.setRenderHint(QPainter::Antialiasing, true);

    // 1. Synthetic studio backdrop (deep cinematic gradient + subtle rim light).
    QLinearGradient bg(0, 0, w, h);
    bg.setColorAt(0.0, QColor(18, 22, 34));
    bg.setColorAt(0.55, QColor(24, 29, 46));
    bg.setColorAt(1.0, QColor(15, 18, 28));
    p.fillRect(0, 0, w, h, bg);

    const float keyShift = static_cast<float>(std::sin(elapsedSec_ * 0.7)) * 38.f;
    QRadialGradient keyLight(w * 0.5 + keyShift, h * 0.42, w * 0.48);
    keyLight.setColorAt(0.0, QColor(88, 128, 220, 62));
    keyLight.setColorAt(0.6, QColor(145, 76, 178, 28));
    keyLight.setColorAt(1.0, QColor(0, 0, 0, 0));
    p.fillRect(0, 0, w, h, keyLight);

    // Subtle synthetic studio grid lines.
    p.setPen(QPen(QColor(255, 255, 255, 11), 1.0));
    for (int x = 60; x < w; x += 60) p.drawLine(x, 0, x, h);
    for (int y = 60; y < h; y += 60) p.drawLine(0, y, w, y);

    const bool isClean       = viewModel_ != nullptr && viewModel_->cleanOutput();
    const bool isDisappeared = viewModel_ != nullptr && viewModel_->disappeared();

    // 2. Synthetic presenter silhouette (always visible on Clean; hidden if Disappeared on Processed).
    const float headX = w * 0.50f + static_cast<float>(std::sin(elapsedSec_ * 1.1)) * 12.f;
    const float headY = h * 0.36f + static_cast<float>(std::cos(elapsedSec_ * 1.6)) * 5.f;
    if (isClean || !isDisappeared) {
        QLinearGradient silGrad(headX, headY - 70, headX, h);
        silGrad.setColorAt(0.0, QColor(62, 72, 98, 225));
        silGrad.setColorAt(1.0, QColor(34, 40, 58, 240));
        p.setPen(QPen(QColor(135, 165, 235, 75), 2.0));
        p.setBrush(silGrad);

        // Head & shoulders silhouette.
        p.drawEllipse(QPointF(headX, headY), 58.0, 68.0);
        QPainterPath shoulders;
        shoulders.moveTo(headX - 165.0, h + 10.0);
        shoulders.cubicTo(headX - 155.0, headY + 86.0, headX - 65.0, headY + 78.0, headX, headY + 84.0);
        shoulders.cubicTo(headX + 65.0, headY + 78.0, headX + 155.0, headY + 86.0, headX + 165.0, h + 10.0);
        shoulders.closeSubpath();
        p.drawPath(shoulders);

        // Subtle tracking anchor hint on face.
        p.setPen(QPen(QColor(94, 234, 212, 110), 1.2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(headX, headY), 74.0, 84.0);
    }

    // 3. VFX Layers — completely bypassed when Clean output is active (ARCHITECTURE §7.2).
    if (!isClean && viewModel_ != nullptr) {
        for (const auto& layer : viewModel_->currentLayerStack().layers) {
            if (!layer.enabled || layer.opacity <= 0.001f) continue;

            if (layer.effectType == "danji.soft_bloom") {
                const float strength = paramFloat(layer.params, "strength", 0.55f) * layer.opacity;
                QRadialGradient bloom(headX, headY, w * 0.36);
                bloom.setColorAt(0.0, QColor(255, 160, 210, static_cast<int>(50 * strength)));
                bloom.setColorAt(0.6, QColor(120, 170, 255, static_cast<int>(24 * strength)));
                bloom.setColorAt(1.0, QColor(0, 0, 0, 0));
                p.fillRect(0, 0, w, h, bloom);
            } else if (layer.effectType == "danji.neon_aura" && !isDisappeared) {
                const QColor auraCol = paramColor(layer.params, "aura_color", QColor(62, 194, 255));
                const float  inten   = paramFloat(layer.params, "intensity", 1.2f) * layer.opacity;
                QRadialGradient aura(headX, headY + 40.f, 210.f);
                QColor a0 = auraCol;
                a0.setAlphaF(std::clamp(0.32f * inten, 0.f, 0.75f));
                aura.setColorAt(0.0, a0);
                aura.setColorAt(0.7, QColor::fromRgbF(auraCol.redF(), auraCol.greenF(), auraCol.blueF(), 0.08f));
                aura.setColorAt(1.0, QColor(0, 0, 0, 0));
                p.fillRect(0, 0, w, h, aura);
            } else if (layer.effectType == "danji.sakura_petals") {
                const QColor tint = paramColor(layer.params, "tint_color", QColor(255, 184, 214));
                const float  wind = paramFloat(layer.params, "wind_strength", 0.35f);
                const int    cnt  = std::clamp(static_cast<int>(paramFloat(layer.params, "emission_rate", 22.f)), 6, 48);
                p.setPen(Qt::NoPen);
                for (int i = 0; i < cnt; ++i) {
                    const float seed = static_cast<float>(i) * 1.73f;
                    const float x = std::fmod(hashFloat(i * 19U + 3U) + static_cast<float>(elapsedSec_) * (0.06f + wind * 0.08f) + 2.f, 1.1f) - 0.05f;
                    const float y = std::fmod(hashFloat(i * 37U + 7U) + static_cast<float>(elapsedSec_) * (0.11f + hashFloat(i * 11U) * 0.07f), 1.1f) - 0.05f;
                    const float rot = static_cast<float>(elapsedSec_) * 70.f + seed * 57.f;
                    const float r   = 7.f + hashFloat(i * 53U) * 7.f;
                    p.save();
                    p.translate(x * w, y * h);
                    p.rotate(rot);
                    QColor c = tint;
                    c.setAlphaF(std::clamp(0.82f * layer.opacity, 0.f, 1.f));
                    p.setBrush(c);
                    p.drawEllipse(QPointF(0.0, 0.0), r, r * (0.45 + 0.35 * std::abs(std::cos(elapsedSec_ * 2.5 + seed))));
                    p.restore();
                }
            } else if (layer.effectType == "danji.starlight_sparkle") {
                const QColor starCol = paramColor(layer.params, "star_color", QColor(255, 235, 140));
                const float  speed   = paramFloat(layer.params, "twinkle_speed", 1.4f);
                const int    cnt     = std::clamp(static_cast<int>(paramFloat(layer.params, "sparkle_count", 40.f)), 8, 48);
                p.setPen(Qt::NoPen);
                for (int i = 0; i < cnt; ++i) {
                    const float ang  = hashFloat(i * 41U + 5U) * 6.283185f;
                    const float dist = 70.f + hashFloat(i * 73U + 9U) * 190.f;
                    const float sx   = headX + std::cos(ang) * dist;
                    const float sy   = headY + 20.f + std::sin(ang) * dist * 0.72f;
                    const float tw   = 0.5f + 0.5f * std::sin(static_cast<float>(elapsedSec_) * speed * 5.f + i * 1.9f);
                    const float r    = (6.f + hashFloat(i * 29U) * 10.f) * tw;
                    QColor c = starCol;
                    c.setAlphaF(std::clamp(tw * layer.opacity, 0.f, 1.f));
                    p.setBrush(c);
                    QPainterPath star;
                    star.moveTo(sx, sy - r);
                    star.lineTo(sx + r * 0.22f, sy - r * 0.22f);
                    star.lineTo(sx + r, sy);
                    star.lineTo(sx + r * 0.22f, sy + r * 0.22f);
                    star.lineTo(sx, sy + r);
                    star.lineTo(sx - r * 0.22f, sy + r * 0.22f);
                    star.lineTo(sx - r, sy);
                    star.lineTo(sx - r * 0.22f, sy - r * 0.22f);
                    star.closeSubpath();
                    p.drawPath(star);
                }
            } else if (layer.effectType == "danji.speedlines") {
                const float density = paramFloat(layer.params, "line_density", 0.65f);
                const float inner   = paramFloat(layer.params, "inner_radius", 0.48f) * std::min(w, h) * 0.55f;
                const int   spokes  = static_cast<int>(28 + density * 44);
                const auto  invIt   = layer.params.find("inverted");
                const bool  dark    = (invIt != layer.params.end() && std::holds_alternative<bool>(invIt->second) && std::get<bool>(invIt->second));
                QColor lineCol      = dark ? QColor(12, 14, 22) : QColor(245, 248, 255);
                lineCol.setAlphaF(std::clamp(0.55f * layer.opacity, 0.f, 1.f));
                p.setPen(QPen(lineCol, 2.0));
                const std::uint32_t tick = static_cast<std::uint32_t>(elapsedSec_ * 14.0);
                for (int i = 0; i < spokes; ++i) {
                    const float a   = (static_cast<float>(i) / spokes) * 6.283185f;
                    const float jit = hashFloat(i * 17U + tick * 31U);
                    if (jit < 0.35f) continue;
                    const float r0 = inner + jit * 48.f;
                    const float r1 = std::hypot(static_cast<float>(w), static_cast<float>(h)) * 0.65f;
                    p.drawLine(QPointF(headX + std::cos(a) * r0, headY + std::sin(a) * r0),
                               QPointF(headX + std::cos(a) * r1, headY + std::sin(a) * r1));
                }
            } else if (layer.effectType == "danji.heart_particles") {
                const QColor c1 = paramColor(layer.params, "primary_color", QColor(255, 71, 143));
                const QColor c2 = paramColor(layer.params, "secondary_color", QColor(255, 158, 209));
                const float  glow = paramFloat(layer.params, "glow_intensity", 1.35f);

                for (const auto& heart : hearts_) {
                    if (heart.life <= 0.f) continue;
                    const float t      = std::clamp(heart.age / heart.life, 0.f, 1.f);
                    const float popIn  = std::clamp(t / 0.12f, 0.f, 1.f);
                    const float fade   = 1.f - std::clamp((t - 0.65f) / 0.35f, 0.f, 1.f);
                    const float alpha  = popIn * fade * layer.opacity;
                    const QColor col   = QColor::fromRgbF(
                        c1.redF() + (c2.redF() - c1.redF()) * heart.colorMix,
                        c1.greenF() + (c2.greenF() - c1.greenF()) * heart.colorMix,
                        c1.blueF() + (c2.blueF() - c1.blueF()) * heart.colorMix);
                    const float rot = std::sin(heart.age * 2.4f + heart.phase) * 0.25f;
                    drawAnimeHeart(p, heart.x * w, heart.y * h, heart.size * (0.65f + 0.35f * popIn),
                                   rot, col, alpha, glow);
                }
            }
        }
    }

    // 4. Subtle synthetic frame telemetry watermark (bottom-left).
    p.setPen(QColor(215, 224, 240, 155));
    p.setFont(QFont(QStringLiteral("Consolas"), 10));
    p.drawText(16, h - 16,
               QStringLiteral("SYNTHETIC CAM · 1920x1080@60 · FRAME #%1 · %2")
                   .arg(frameIndex_)
                   .arg(isClean ? QStringLiteral("CLEAN BYPASS") : QStringLiteral("VFX COMPOSITE")));
}

QSGNode* SyntheticPreviewItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGSimpleTextureNode*>(oldNode);
    if (node == nullptr) {
        node = new QSGSimpleTextureNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
    }

    if (frameDirty_ && window() != nullptr) {
        QSGTexture* tex = window()->createTextureFromImage(frameBuffer_);
        node->setTexture(tex);
        frameDirty_ = false;
    }

    node->setRect(boundingRect());
    return node;
}

}  // namespace danji::ui
