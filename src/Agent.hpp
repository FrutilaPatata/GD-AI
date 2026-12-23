#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <istream>
#include <limits>
#include <ostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace gdai {
// Fixed topology: 48 observations -> 16 tanh units -> one held/released output.
inline constexpr size_t Inputs = 48, Hidden = 16;
inline constexpr size_t Weights = (Inputs + 1) * Hidden + Hidden + 1;
using Observation = std::array<double, Inputs>;
struct Brain {
    std::array<double, Weights> weights{};
    double evaluate(Observation const& observation) const {
        std::array<double, Hidden> hidden{};
        size_t w = 0;
        for (auto& activation : hidden) {
            double sum = weights[w++];
            for (auto input : observation)
                sum += weights[w++] * (std::isfinite(input) ? std::clamp(input, -1.0, 1.0) : 0.0);
            activation = std::tanh(sum);
        }
        double sum = weights[w++];
        for (auto activation : hidden) sum += weights[w++] * activation;
        return std::tanh(sum);
    }
    bool held(Observation const& observation, bool previous) const {
        auto output = evaluate(observation);
        // Hysteresis prevents numerical noise from becoming rapid click spam.
        return output > 0.08 ? true : output < -0.08 ? false : previous;
    }
};

class Evolution {
    struct Individual { Brain brain; double fitness = -1.0; };
    std::vector<Individual> m_population;
    std::mt19937_64 m_rng;
    double m_mutation;
    size_t m_index = 0, m_generation = 1;
    uint64_t m_attempts = 0;
    Brain m_best;
    double m_bestFitness = -1.0;

    Brain randomBrain() {
        Brain result;
        std::normal_distribution<double> noise(0.0, 0.35);
        for (auto& w : result.weights) w = noise(m_rng);
        return result;
    }
    Brain mutate(Brain const& parent) {
        auto child = parent;
        std::normal_distribution<double> noise(0.0, m_mutation);
        std::bernoulli_distribution change(0.25);
        for (auto& w : child.weights)
            if (change(m_rng)) w = std::clamp(w + noise(m_rng), -8.0, 8.0);
        return child;
    }
    void nextGeneration() {
        std::stable_sort(m_population.begin(), m_population.end(), [](auto const& a, auto const& b) {
            return a.fitness > b.fitness;
        });
        size_t eliteCount = std::max(size_t(1), m_population.size() / 8);
        auto parents = m_population;
        // Carry the all-time champion even when an entire generation regresses.
        m_population[0] = {m_best, -1.0};
        for (size_t i = 1; i < m_population.size(); ++i) {
            if (i < eliteCount) m_population[i] = {parents[i].brain, -1.0};
            else if (i % 10 == 0) m_population[i] = {randomBrain(), -1.0};
            else {
                std::uniform_int_distribution<size_t> pick(0, eliteCount - 1);
                auto parent = pick(m_rng);
                m_population[i] = {mutate(parent == 0 ? m_best : parents[parent].brain), -1.0};
            }
        }
        m_index = 0;
        ++m_generation;
    }
public:
    Evolution(size_t population = 32, double mutation = 0.15, uint64_t seed = 0)
        : m_rng(seed), m_mutation(mutation) {
        if (population < 8 || population > 256 || !std::isfinite(mutation) || mutation <= 0 || mutation > 2)
            throw std::invalid_argument("invalid evolution settings");
        m_population.resize(population);
        for (auto& individual : m_population) individual.brain = randomBrain();
    }
    Brain const& current() const { return m_population[m_index].brain; }
    Brain const& best() const { return m_best; }
    double bestFitness() const { return m_bestFitness; }
    bool hasBest() const { return m_bestFitness >= 0; }
    size_t generation() const { return m_generation; }
    size_t individual() const { return m_index + 1; }
    size_t population() const { return m_population.size(); }
    uint64_t attempts() const { return m_attempts; }
    bool finish(double percent, bool completed = false) {
        if (!std::isfinite(percent)) percent = 0;
        // A death at visually rounded 100% must not equal a native finish.
        auto fitness = completed ? 100.0 : std::clamp(percent, 0.0, 99.999);
        m_population[m_index].fitness = fitness;
        bool improved = fitness > m_bestFitness;
        if (improved) { m_bestFitness = fitness; m_best = current(); }
        ++m_attempts;
        if (++m_index == m_population.size()) nextGeneration();
        return improved;
    }
    void seedChampion(Brain const& brain, double fitness) {
        if (!std::isfinite(fitness) || fitness < 0 || fitness > 100 ||
            std::any_of(brain.weights.begin(), brain.weights.end(), [](double w) { return !std::isfinite(w) || std::abs(w) > 8; }))
            throw std::invalid_argument("invalid champion");
        m_best = brain;
        m_bestFitness = fitness;
        m_population[0] = {brain, -1.0};
        for (size_t i = 1; i < m_population.size(); ++i) m_population[i] = {mutate(brain), -1.0};
        m_index = 0;
    }
};

// A stable non-security fingerprint isolates edited levels, including local ID 0.
inline uint64_t levelFingerprint(std::string const& data) {
    uint64_t value = 14695981039346656037ull;
    for (unsigned char c : data) { value ^= c; value *= 1099511628211ull; }
    return value;
}
struct Model {
    uint64_t fingerprint = 0;
    int decisionTicks = 4;
    double fitness = 0;
    Brain brain;
};
inline void writeModel(std::ostream& out, Model const& model) {
    out << "GD-AI-1 " << Inputs << ' ' << Hidden << ' ' << model.fingerprint << ' '
        << model.decisionTicks << ' ' << std::setprecision(17) << model.fitness << '\n';
    for (auto weight : model.brain.weights) out << weight << '\n';
    if (!out) throw std::runtime_error("could not write model");
}
inline Model readModel(std::istream& in, uint64_t expectedFingerprint) {
    Model model;
    std::string magic;
    size_t inputs = 0, hidden = 0;
    if (!(in >> magic >> inputs >> hidden >> model.fingerprint >> model.decisionTicks >> model.fitness) ||
        magic != "GD-AI-1" || inputs != Inputs || hidden != Hidden || model.fingerprint != expectedFingerprint ||
        model.decisionTicks < 1 || model.decisionTicks > 60 || !std::isfinite(model.fitness) || model.fitness < 0 || model.fitness > 100)
        throw std::runtime_error("incompatible or invalid model header");
    for (auto& weight : model.brain.weights)
        if (!(in >> weight) || !std::isfinite(weight) || std::abs(weight) > 8)
            throw std::runtime_error("invalid model weights");
    in >> std::ws;
    if (!in.eof()) throw std::runtime_error("unexpected model data");
    return model;
}
}
