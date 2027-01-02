#pragma once

#include "core/dsp_util.h"

#include <array>
#include <cmath>

namespace proto {

// A short hammer/string collision, solved at onset. Millimetres and
// milliseconds keep hammer speed in m/s. During contact the vibrating
// string pushes back on the felt. After separation, its free modal
// response supplies both amplitude and phase for the long decay.
struct HammerContact {
    static constexpr int observed = 20;
    std::array<double, observed> magnitude{}, phase{};
    double centroid = 0, impulse = 0;

    void strike(int key, double hz, double stiffness, double point, double velocity,
                double felt, double pad) {
        constexpr int modes = 40;
        constexpr double dt = 1. / 96.; // 96 kHz independent of the host rate
        const double length = std::min(1.7, 1.245 * std::pow(65.4 / hz, .879));
        const double mass = 735. / (4. * hz * hz * length);
        const double strings = 1. + clampd((key - 27.) / 8., 0., 1.) + clampd((key - 39.) / 10., 0., 1.);
        const double hammerMass = .0118 - .0076 * clampd((key - 36.) / 60., 0., 1.);
        const double ratio = std::min(6., 2. * hammerMass / (mass * strings));
        const double travel = std::max(.16, (.352 + .614 * felt) * std::sqrt(pad) /
                                            (1. + std::pow(hz / 448., 1.1)));
        // Set the quadratic felt stiffness so a 3 m/s hammer against a
        // rigid stop would store its initial kinetic energy at 'travel'.
        const double spring = 13.5 / (travel * travel * travel);
        double c[modes], s[modes], shape[modes], position[modes], omega[modes];
        double re[modes]{}, im[modes]{};
        int n = 0;
        for (int i = 0; i < modes; ++i) {
            const double h = i + 1.;
            const double f = h * hz * std::sqrt((1. + stiffness * h * h) / (1. + stiffness));
            if (f >= 34560.) break;
            omega[i] = f * (kTwoPi / 1000.);
            c[i] = std::cos(dt * omega[i]);
            s[i] = std::sin(dt * omega[i]);
            const double footprint = .005 * h / length;
            shape[i] = std::sin(kPi * h * point) * std::exp(-.5 * footprint * footprint);
            position[i] = shape[i] / omega[i];
            ++n;
        }

        impulse = centroid = 0;
        int frames = 0, last = 0;
        double speed = .19 + 4.75 * velocity, y = 0;
        for (; frames < 768; ++frames) {
            double compression = y, closing = speed;
            for (int i = 0; i < n; ++i) {
                compression -= im[i] * position[i];
                closing -= re[i] * shape[i];
            }
            // Allow a reflected pulse to contact the hammer again. Stop
            // only once the rebounding hammer is clear of the course.
            if (compression < -.4 && speed < 0. && frames > last + 72) break;
            const double push = std::max(0., compression);
            const double dv = std::min(10., dt * spring * push * push * std::max(0., 1. + .13 * closing));
            if (dv > 0.) last = frames;
            impulse += dv;
            centroid += dv * (frames * dt);
            speed -= dv;
            y += speed * dt;
            const double transferred = ratio * dv;
            for (int i = 0; i < n; ++i) {
                const double v = re[i] + shape[i] * transferred;
                re[i] = c[i] * v - s[i] * im[i];
                im[i] = s[i] * v + c[i] * im[i];
            }
        }
        const double scale = std::max(1.e-12, impulse * ratio);
        centroid /= std::max(1.e-12, impulse);
        for (int i = 0; i < observed; ++i) {
            if (i >= n || std::abs(shape[i]) < 1.e-9) {
                magnitude[i] = phase[i] = 0.;
                continue;
            }
            // Remove the free rotation and the signed contact shape.
            // The latter is applied once by the bridge radiation model.
            const double gain = 1. / (shape[i] * scale);
            magnitude[i] = std::hypot(im[i], re[i]) * std::abs(gain);
            phase[i] = std::atan2(im[i] * gain, re[i] * gain) - omega[i] * frames * dt;
        }
    }
};
} // namespace proto
