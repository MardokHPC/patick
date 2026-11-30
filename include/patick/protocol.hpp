#pragma once
// Measurement protocol: the contract constants and their refusal.

#include <cstdint>

namespace patick {

enum class protocol_error {
    none,
    warmup,
    runs,
    min_samples,
    min_run_ns,
    max_run_ns,
    max_total_ns,
    max_spread,
    threshold,
};

struct protocol_check {
    protocol_error error = protocol_error::none;

    bool ok() const noexcept { return error == protocol_error::none; }
    explicit operator bool() const noexcept { return ok(); }

    /// The field that differs, empty when valid.
    const char* field() const noexcept;
    /// What the contract requires, as a sentence for the user.
    const char* reason() const noexcept;
};

inline const char* protocol_check::field() const noexcept {
    switch (error) {
        case protocol_error::none: return "";
        case protocol_error::warmup: return "warmup";
        case protocol_error::runs: return "runs";
        case protocol_error::min_samples: return "min_samples";
        case protocol_error::min_run_ns: return "min_run_ns";
        case protocol_error::max_run_ns: return "max_run_ns";
        case protocol_error::max_total_ns: return "max_total_ns";
        case protocol_error::max_spread: return "max_spread";
        case protocol_error::threshold: return "threshold";
    }
    return "unknown";
}

inline const char* protocol_check::reason() const noexcept {
    switch (error) {
        case protocol_error::none: return "valid";
        case protocol_error::warmup: return "the protocol warms up 3 runs";
        case protocol_error::runs: return "the protocol runs 7 times";
        case protocol_error::min_samples: return "a run takes at least 100 samples";
        case protocol_error::min_run_ns: return "a run lasts at least 100 ms";
        case protocol_error::max_run_ns: return "a run stops after 2 s";
        case protocol_error::max_total_ns: return "the protocol stops after 60 s";
        case protocol_error::max_spread: return "the run medians must fit in 2%";
        case protocol_error::threshold: return "the verdict threshold is 5%";
    }
    return "unknown";
}

struct protocol {
    std::int32_t warmup = 3;
    std::int32_t runs = 7;
    std::uint32_t min_samples = 100;
    std::uint64_t min_run_ns = 100'000'000ull;
    std::uint64_t max_run_ns = 2'000'000'000ull;
    std::uint64_t max_total_ns = 60'000'000'000ull;
    double max_spread = 0.02;
    double threshold = 0.05;

    static constexpr protocol defaults() noexcept { return protocol{}; }

    /// Empty check when the record is the contract, the first differing field otherwise.
    protocol_check validate() const noexcept {
        const protocol contract;
        if (warmup != contract.warmup) return {protocol_error::warmup};
        if (runs != contract.runs) return {protocol_error::runs};
        if (min_samples != contract.min_samples) return {protocol_error::min_samples};
        if (min_run_ns != contract.min_run_ns) return {protocol_error::min_run_ns};
        if (max_run_ns != contract.max_run_ns) return {protocol_error::max_run_ns};
        if (max_total_ns != contract.max_total_ns) return {protocol_error::max_total_ns};
        if (max_spread != contract.max_spread) return {protocol_error::max_spread};
        if (threshold != contract.threshold) return {protocol_error::threshold};
        return {};
    }

    friend bool operator==(const protocol&, const protocol&) = default;
};

inline protocol_check validate(const protocol& p) noexcept { return p.validate(); }

}  // namespace patick
