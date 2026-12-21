#include "boot_memory.hpp"
#include "dol.hpp"
#include "functions.hpp"
#include "gekko_video_clock.hpp"
#include "guest_memory.hpp"
#include "qilin/rt/report.hpp"
#include "qilin/rt/system.hpp"

#if defined(QILIN_GENERATED_DATA_CACHE) && QILIN_GENERATED_DATA_CACHE == 1
#include "qilin_data_cache.hpp"
#endif
#if defined(QILIN_RUNTIME_DATA_MMIO)
#include "gekko_audio_control.hpp"
#include "gekko_dsp_control.hpp"
#include "gekko_exi_control.hpp"
#include "gekko_memory_interface.hpp"
#include "gekko_processor_interface.hpp"
#include "gekko_serial_control.hpp"
#include "gekko_serial_poll.hpp"
#include "gekko_serial_ram.hpp"
#include "qilin_data_mmio.hpp"
#endif
#if defined(QILIN_GENERATED_L2_CACHE) && QILIN_GENERATED_L2_CACHE == 1
#include "gekko_vector_snapshot.hpp"
#include "qilin_l2_cache.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

#if defined(QILIN_GENERATED_IMMUTABLE_TEXT) && QILIN_GENERATED_IMMUTABLE_TEXT == 1
constexpr bool generated_has_text_guard = true;
#else
constexpr bool generated_has_text_guard = false;
#endif

#if defined(QILIN_GENERATED_CHECKED_CODE) && QILIN_GENERATED_CHECKED_CODE == 1
constexpr bool generated_has_checked_code = true;
#else
constexpr bool generated_has_checked_code = false;
#endif

struct ProbeOptions {
    std::optional<av_flipper::GameCubeVideoMode> video_mode;
    bool immutable_code = false;
    bool data_cache = false;
    bool l2_cache = false;
    bool checked_code = false;
    bool processor_interface = false;
    bool memory_interface = false;
    bool dsp_control = false;
    bool audio_control = false;
    bool exi_control = false;
    bool empty_serial_port = false;
    bool serial_poll = false;
    bool disconnected_controllers = false;
    std::optional<av_flipper::GekkoVideoClockRate> video_clock;

    bool uses_mmio() const
    {
        return processor_interface || memory_interface || dsp_control || audio_control ||
               exi_control || empty_serial_port || serial_poll || disconnected_controllers || video_clock;
    }
    bool uses_data_cache() const { return data_cache || l2_cache || checked_code || uses_mmio(); }
};

#if defined(QILIN_GENERATED_L2_CACHE) && QILIN_GENERATED_L2_CACHE == 1
struct VectorBaseline {
    std::span<const std::uint8_t> backing;
    av_flipper::GekkoVectorSnapshot snapshot;
};

thread_local const VectorBaseline* vector_baseline = nullptr;

void report_vector_changes(const VectorBaseline& baseline)
{
    const auto current = av_flipper::snapshot_gekko_vectors(baseline.backing);
    if (!current) {
        return;
    }
    const auto changes = av_flipper::diff_gekko_vectors(baseline.snapshot, *current);
    std::fprintf(stderr, "  physical MEM1 backing changed in %zu of %zu Gekko vector slots\n",
                 changes.size(), av_flipper::gekko_vector_regions.size());
    for (const auto& change : changes) {
        std::fprintf(stderr, "    0x%04X %.*s: %zu bytes, offsets [0x%02zX, 0x%02zX)\n",
                     static_cast<unsigned>(change.region.physical_address),
                     static_cast<int>(change.region.name.size()), change.region.name.data(),
                     change.changed_bytes, change.first_changed, change.end_changed);
    }
}
#endif

std::optional<av_flipper::GameCubeVideoMode> parse_video_mode(std::string_view name)
{
    using Mode = av_flipper::GameCubeVideoMode;
    if (name == "ntsc") return Mode::ntsc;
    if (name == "pal") return Mode::pal;
    if (name == "mpal") return Mode::mpal;
    return std::nullopt;
}

void call_entry(qilin::rt::Cpu& cpu, std::uint32_t address)
{
    std::cerr << "Entering translated DOL at 0x" << std::hex << address << std::endl;
    qilin::rt::call(cpu, address);
    std::cout << "Translated entry returned.\n";
}

bool call_with_data_cache(qilin::rt::Cpu& cpu, std::uint32_t address,
                          std::span<std::byte> memory, const ProbeOptions& options)
{
#if defined(QILIN_GENERATED_DATA_CACHE) && QILIN_GENERATED_DATA_CACHE == 1
    const bool timed_devices = options.disconnected_controllers || options.empty_serial_port;
    const bool use_l2_cache = options.l2_cache || options.checked_code || timed_devices;
    const std::span backing{reinterpret_cast<std::uint8_t*>(memory.data()), memory.size()};
    std::unique_ptr<av_flipper::GekkoL2Cache> lower;
#if defined(QILIN_GENERATED_L2_CACHE) && QILIN_GENERATED_L2_CACHE == 1
    if (use_l2_cache) {
        lower = std::make_unique<av_flipper::GekkoL2Cache>(backing);
    }
#else
    if (use_l2_cache) {
        std::cerr << "An L2 probe requires a Qilin translation made with --l2-timing.\n";
        return false;
    }
#endif
    const auto cache = std::make_unique<av_flipper::GekkoDataCache>(backing, lower.get());
    const auto hooks = av_flipper::make_qilin_data_cache_hooks(*cache);
#if defined(QILIN_RUNTIME_DATA_MMIO)
    av_flipper::GuestBus bus;
    av_flipper::GekkoProcessorInterface processor_interface;
    av_flipper::GekkoMemoryInterface memory_interface;
    av_flipper::GekkoDspControl dsp_control;
    av_flipper::GekkoAudioControl audio_control;
    using Exi = av_flipper::GekkoExiControl;
    Exi exi_control(options.empty_serial_port ? Exi::Mode::empty_serial_port : Exi::Mode::idle);
    using SerialMode = av_flipper::GekkoSerialControl::Mode;
    av_flipper::GekkoSerialControl serial_control(
        options.disconnected_controllers ? SerialMode::disconnected : SerialMode::idle);
    av_flipper::GekkoSerialPoll serial_poll;
    av_flipper::GekkoSerialRam serial_ram;
    av_flipper::GekkoVideoClock video_clock(options.video_clock.value_or(av_flipper::GekkoVideoClockRate::mhz_27));
    const auto mmio = av_flipper::make_qilin_data_mmio_hooks(bus);
    if (options.processor_interface || timed_devices) {
        if (!bus.map_device(av_flipper::GekkoProcessorInterface::uncached_base,
                            av_flipper::GekkoProcessorInterface::register_size,
                            processor_interface.device())) {
            std::cerr << "Could not map GameCube Processor Interface registers.\n";
            return false;
        }
    }
    if (options.memory_interface) {
        if (!bus.map_device(av_flipper::GekkoMemoryInterface::uncached_base,
                            av_flipper::GekkoMemoryInterface::register_size,
                            memory_interface.device())) {
            std::cerr << "Could not map GameCube Memory Interface registers.\n";
            return false;
        }
    }
    if (options.dsp_control) {
        if (!bus.map_device(av_flipper::GekkoDspControl::uncached_base,
                            av_flipper::GekkoDspControl::register_size, dsp_control.device())) {
            std::cerr << "Could not map GameCube DSP control register.\n";
            return false;
        }
    }
    if (options.audio_control) {
        if (!bus.map_device(av_flipper::GekkoAudioControl::uncached_base,
                            av_flipper::GekkoAudioControl::register_size, audio_control.device())) {
            std::cerr << "Could not map GameCube audio control register.\n";
            return false;
        }
    }
    if (options.exi_control || options.empty_serial_port) {
        const auto& bases = Exi::uncached_bases;
        for (std::size_t channel = 0; channel < bases.size(); ++channel) {
            if (!bus.map_device(bases[channel], Exi::register_size, exi_control.device(channel)) ||
                !bus.map_device(bases[channel] + Exi::transfer_control_offset, Exi::register_size,
                                exi_control.transfer_control_device(channel))) {
                std::cerr << "Could not map GameCube EXI control register.\n";
                return false;
            }
        }
        if (options.empty_serial_port &&
            !bus.map_device(bases.front() + Exi::immediate_offset, Exi::register_size,
                            exi_control.immediate_device())) {
            std::cerr << "Could not map GameCube EXI immediate data register.\n";
            return false;
        }
    }
    if (options.video_clock) {
        if (!bus.map_device(av_flipper::GekkoVideoClock::uncached_base, av_flipper::GekkoVideoClock::register_size,
                            video_clock.device())) {
            std::cerr << "Could not map GameCube VI clock register.\n";
            return false;
        }
    }
    if (options.serial_poll || options.disconnected_controllers) {
        using SerialControl = av_flipper::GekkoSerialControl;
        if (!bus.map_device(av_flipper::GekkoSerialPoll::uncached_base, av_flipper::GekkoSerialPoll::register_size,
                            serial_poll.device()) ||
            !bus.map_device(SerialControl::uncached_base, SerialControl::register_size, serial_control.device()) ||
            !bus.map_device(SerialControl::status_base, SerialControl::register_size,
                            serial_control.status_device()) ||
            !bus.map_device(av_flipper::GekkoSerialRam::uncached_base,
                            av_flipper::GekkoSerialRam::register_size, serial_ram.device())) {
            std::cerr << "Could not map GameCube SI registers.\n";
            return false;
        }
    }
    if (options.uses_mmio()) {
        cpu.data_mmio = &mmio;
    }
#endif
    cpu.data_cache = &hooks;
#if defined(QILIN_GENERATED_L2_CACHE) && QILIN_GENERATED_L2_CACHE == 1
    if (lower) {
        std::optional<VectorBaseline> baseline;
        if (options.checked_code) {
            const auto snapshot = av_flipper::snapshot_gekko_vectors(backing);
            if (snapshot) {
                baseline.emplace(VectorBaseline{backing, *snapshot});
            }
        }
        qilin::rt::InstructionCache instructions;
        av_flipper::QilinL2Context l2_context{*lower};
#if defined(QILIN_RUNTIME_DATA_MMIO)
        struct TimedDevices {
            av_flipper::GekkoSerialControl& serial;
            av_flipper::GekkoExiControl& expansion;
            av_flipper::GekkoProcessorInterface& processor;
        } devices{serial_control, exi_control, processor_interface};
        if (timed_devices) {
            l2_context.clock_context = &devices;
            l2_context.advance_devices = [](void* context, std::uint32_t ticks) {
                const auto& devices = *static_cast<TimedDevices*>(context);
                devices.serial.advance_cycles(ticks);
                devices.expansion.advance_cycles(ticks);
                devices.processor.set_serial_interrupt(devices.serial.interrupt_asserted());
                devices.processor.set_expansion_interrupt(devices.expansion.interrupt_asserted());
            };
        }
#endif
        const auto lower_hooks = av_flipper::make_qilin_l2_cache_hooks(l2_context);
        cpu.instruction_cache = &instructions;
        cpu.l2_cache = &lower_hooks;
        // The timed probe starts with fixed cached/uncached MEM1 translations.
        constexpr std::uint32_t instruction_translation = 0x20u;
        constexpr std::uint32_t data_translation = 0x10u;
        cpu.msr |= instruction_translation | data_translation;
        std::cerr << "Fixed MEM1 translation, initial MSR 0x" << std::hex << cpu.msr << '\n';
        vector_baseline = baseline ? &*baseline : nullptr;
        qilin::rt::on_fatal([](const char*) {
            if (const auto* state = qilin::rt::thread_cpu()) {
                std::fprintf(stderr, "  modeled MSR=%08X after %llu guest instructions\n",
                             static_cast<unsigned>(state->msr),
                             static_cast<unsigned long long>(state->modeled_instructions));
            }
            if (vector_baseline) {
                report_vector_changes(*vector_baseline);
            }
            std::fflush(stderr);
        });
        call_entry(cpu, address);
        qilin::rt::on_fatal(nullptr);
        vector_baseline = nullptr;
        if (baseline) {
            report_vector_changes(*baseline);
        }
        cpu.l2_cache = nullptr;
        cpu.instruction_cache = nullptr;
    } else
#endif
    {
        call_entry(cpu, address);
    }
    cpu.data_cache = nullptr;
#if defined(QILIN_RUNTIME_DATA_MMIO)
    cpu.data_mmio = nullptr;
#endif
    return true;
#else
    (void)cpu;
    (void)address;
    (void)memory;
    (void)options;
    std::cerr << "This probe requires a translation and runtime built with the Qilin data-cache patch.\n";
    return false;
#endif
}

template <typename Cpu>
bool call_with_guarded_text(Cpu& cpu, std::uint32_t address, const av_flipper::DolTextRanges& text,
                            std::span<std::byte> memory, const ProbeOptions& options)
{
    if constexpr (generated_has_text_guard && requires { cpu.immutable_text; cpu.immutable_code = true; }) {
        if (options.checked_code) {
            if constexpr (generated_has_checked_code && requires { cpu.checked_code = true; }) {
                cpu.checked_code = true;
            } else {
                std::cerr << "Checked-code probing requires the Qilin fetched-word patch and --l2-timing.\n";
                return false;
            }
        }
        using Range = std::remove_const_t<typename decltype(cpu.immutable_text)::element_type>;
        std::array<Range, av_flipper::DolTextRanges{}.size()> ranges{};
        std::size_t count = 0;
        for (const auto& range : text) {
            if (range.size != 0) {
                ranges[count++] = Range{range.address, range.size};
            }
        }
        cpu.immutable_text = {ranges.data(), count};
        cpu.immutable_code = !options.checked_code;
        bool returned = true;
        if (options.uses_data_cache()) {
            returned = call_with_data_cache(cpu, address, memory, options);
        } else {
            call_entry(cpu, address);
        }
        cpu.immutable_code = false;
        if constexpr (requires { cpu.checked_code = false; }) {
            cpu.checked_code = false;
        }
        cpu.immutable_text = {};
        return returned;
    }
    std::cerr << "This probe requires the Qilin immutable-text write guard in both the translation and runtime.\n";
    return false;
}

int probe(const std::filesystem::path& path, const ProbeOptions& options)
{
#if !defined(QILIN_RUNTIME_DATA_MMIO) || !defined(QILIN_GENERATED_DATA_CACHE)
    if (options.uses_mmio()) {
        std::cerr << "Device probing requires Qilin's guarded data-cache and MMIO patches.\n";
        return 1;
    }
#endif
    constexpr auto ram_start = 0x80000000u;
    constexpr auto ram_size = 24u * 1024 * 1024;
    constexpr auto max_dol_size = std::streamoff{64 * 1024 * 1024};

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = file.tellg();
    if (length < 0 || length > max_dol_size) {
        std::cerr << "Could not open a DOL within the 64 MiB file limit.\n";
        return 1;
    }
    std::vector<std::byte> image(static_cast<std::size_t>(length));
    if (!file.seekg(0) || !file.read(reinterpret_cast<char*>(image.data()),
                                    static_cast<std::streamsize>(length))) {
        std::cerr << "Could not read the complete DOL.\n";
        return 1;
    }

    using namespace qilin;
    const std::span functions(gen::kFunctions, gen::kFunctionCount);
    rt::init({functions, {gen::kReplaced, gen::kReplacedCount}, {gen::kWrapped, gen::kWrappedCount}});
    auto* memory = reinterpret_cast<std::byte*>(rt::guest_ptr(ram_start));
    if (options.video_mode) {
        auto guest_memory = av_flipper::GuestMemory::create(ram_start, {memory, ram_size});
        if (!guest_memory ||
            !av_flipper::initialize_retail_gamecube_boot_memory(*guest_memory, *options.video_mode)) {
            std::cerr << "Could not initialize retail GameCube low memory.\n";
            return 1;
        }
    }
    av_flipper::DolTextRanges text_ranges;
    auto entry = av_flipper::load_dol(image, ram_start, {memory, ram_size}, &text_ranges);
    if (!entry) {
        std::cerr << entry.error() << '\n';
        return 1;
    }
    if (!std::ranges::binary_search(functions, *entry, {}, &rt::FunctionEntry::address)) {
        std::cerr << "The entry point has no linked translation.\n";
        return 1;
    }

    auto cpu = rt::new_cpu();
    rt::set_build("AV-Flipper local DOL entry probe");
    rt::set_thread_cpu(&cpu);
    rt::set_thread_role("entry probe");
    rt::install_crash_handler();
    rt::prepare_crash_stack();
    if (options.immutable_code || options.uses_data_cache()) {
        // Guarded execution covers guest instructions. Native replacements
        // could write guest memory outside this path.
        if (gen::kReplacedCount != 0 || gen::kWrappedCount != 0) {
            std::cerr << "Guarded code probing requires a translation without native replacements or wrappers.\n";
            return 1;
        }
        return call_with_guarded_text(cpu, *entry, text_ranges, {memory, ram_size}, options) ? 0 : 1;
    }
    call_entry(cpu, *entry);
    return 0;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
{
    if (argc < 2) {
        std::cerr << "Usage: av-flipper-entry-probe main.dol [--gamecube-video ntsc|pal|mpal]"
                  << " [--immutable-code|--checked-code] [--data-cache] [--l2-cache]"
                  << " [--processor-interface] [--memory-interface] [--dsp-control] [--audio-control]"
                  << " [--exi-control] [--empty-serial-port] [--video-clock 27|54]"
                  << " [--serial-poll] [--disconnected-controllers]\n";
        return 2;
    }
    ProbeOptions options;
    for (int index = 2; index < argc; ++index) {
        const auto option = std::filesystem::path(argv[index]).string();
        if (option == "--immutable-code" && !options.immutable_code) {
            options.immutable_code = true;
        } else if (option == "--checked-code" && !options.checked_code) {
            options.checked_code = true;
        } else if (option == "--processor-interface" && !options.processor_interface) {
            options.processor_interface = true;
        } else if (option == "--memory-interface" && !options.memory_interface) {
            options.memory_interface = true;
        } else if (option == "--dsp-control" && !options.dsp_control) {
            options.dsp_control = true;
        } else if (option == "--audio-control" && !options.audio_control) {
            options.audio_control = true;
        } else if (option == "--exi-control" && !options.exi_control) {
            options.exi_control = true;
        } else if (option == "--empty-serial-port" && !options.empty_serial_port) {
            options.empty_serial_port = true;
        } else if (option == "--serial-poll" && !options.serial_poll) {
            options.serial_poll = true;
        } else if (option == "--disconnected-controllers" && !options.disconnected_controllers) {
            options.disconnected_controllers = true;
        } else if (option == "--video-clock" && !options.video_clock && index + 1 < argc) {
            const auto rate = std::filesystem::path(argv[++index]).string();
            if (rate == "27") {
                options.video_clock = av_flipper::GekkoVideoClockRate::mhz_27;
            } else if (rate == "54") {
                options.video_clock = av_flipper::GekkoVideoClockRate::mhz_54;
            } else {
                std::cerr << "Select a VI clock of 27 or 54 MHz.\n";
                return 2;
            }
        } else if (option == "--data-cache" && !options.data_cache) {
            options.data_cache = true;
        } else if (option == "--l2-cache" && !options.l2_cache) {
            options.l2_cache = true;
        } else if (option == "--gamecube-video" && !options.video_mode && index + 1 < argc) {
            options.video_mode = parse_video_mode(std::filesystem::path(argv[++index]).string());
            if (!options.video_mode) {
                std::cerr << "Select a GameCube video mode of ntsc, pal, or mpal.\n";
                return 2;
            }
        } else {
            std::cerr << "Invalid or duplicate probe option.\n";
            return 2;
        }
    }
    if (options.immutable_code && options.checked_code) {
        std::cerr << "Choose one of --immutable-code and --checked-code.\n";
        return 2;
    }
    return probe(std::filesystem::path(argv[1]), options);
}
