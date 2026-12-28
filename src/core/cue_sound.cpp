#include "layerc/core/cue_sound.hpp"

#include "layerc/core/cue.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <string_view>
#include <utility>

namespace layerc::core {
namespace {

constexpr std::uint32_t pcm_format = 1;
constexpr std::uint32_t float_format = 3;
constexpr std::uint32_t extensible_format = 0xFFFE;
constexpr std::uint32_t max_source_channels = 8;
constexpr double sample_scale = 32'768.0;
// KSDATAFORMAT_SUBTYPE_*: the format code, then these fourteen bytes.
constexpr std::array<std::uint8_t, 14> subformat_tail{0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
                                                      0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};

using Bytes = std::span<const std::byte>;

[[nodiscard]] std::uint32_t little_endian(const Bytes bytes, const std::size_t offset,
                                          const std::size_t width) {
  std::uint32_t value{};
  for (std::size_t index{}; index < width; ++index)
    value |= std::to_integer<std::uint32_t>(bytes[offset + index]) << (8U * index);
  return value;
}

[[nodiscard]] bool has_tag(const Bytes bytes, const std::size_t offset,
                           const std::string_view tag) {
  return std::memcmp(bytes.data() + offset, tag.data(), tag.size()) == 0;
}

struct Refusal {
  std::string_view message;
  std::string_view fix{};
};

constexpr std::string_view export_again = "Export it again, or choose another WAV file.";
constexpr Refusal incomplete_format{"the WAV format header is incomplete", export_again};
constexpr Refusal damaged_format{"the WAV format header is damaged", export_again};
constexpr Refusal unsupported_format{"this WAV format is not supported",
                                     "Save it as 16-bit, 24-bit or 32-bit float."};
constexpr Refusal cut_off{"the WAV file is cut off or damaged", export_again};
constexpr Refusal no_audio{"the WAV file contains no audio"};

struct Format {
  bool is_float{};
  std::uint32_t channels{};
  std::uint32_t rate{};
  std::uint32_t sample_bytes{};
};

// The format chunk, or why it cannot be used.
[[nodiscard]] std::variant<Format, Refusal> read_format(const Bytes chunk) {
  if (chunk.size() < 16) return incomplete_format;
  auto code = little_endian(chunk, 0, 2);
  Format format{.channels = little_endian(chunk, 2, 2), .rate = little_endian(chunk, 4, 4)};
  const auto block = little_endian(chunk, 12, 2);
  const auto bits = little_endian(chunk, 14, 2);
  if (code == extensible_format) {
    if (chunk.size() < 40 || little_endian(chunk, 16, 2) < 22) return incomplete_format;
    // Fewer valid bits than the container holds would need another scale.
    if (little_endian(chunk, 18, 2) != bits ||
        std::memcmp(chunk.data() + 26, subformat_tail.data(), subformat_tail.size()) != 0)
      return unsupported_format;
    code = little_endian(chunk, 24, 2);
  }
  if (format.channels == 0 || format.channels > max_source_channels)
    return Refusal{"the WAV file does not have 1 to 8 channels", "Save it as mono or stereo."};
  if (format.rate != 44'100 && format.rate != 48'000)
    return Refusal{"the WAV file does not use a 44.1 kHz or 48 kHz sample rate",
                   "Save it at 44.1 kHz or 48 kHz."};
  format.is_float = code == float_format;
  if (!(code == pcm_format && (bits == 16 || bits == 24)) && !(format.is_float && bits == 32))
    return unsupported_format;
  format.sample_bytes = bits / 8;
  if (block != format.channels * format.sample_bytes) return damaged_format;
  return format;
}

// One sample between -1 and 1, or outside for a loud float file.
[[nodiscard]] double read_sample(const Bytes data, const std::size_t offset, const Format &format) {
  const auto raw = little_endian(data, offset, format.sample_bytes);
  if (format.is_float) return std::bit_cast<float>(raw);
  if (format.sample_bytes == 2) return static_cast<std::int16_t>(raw) / sample_scale;
  // Sign-extend from 24 bits.
  return static_cast<std::int32_t>(raw << 8U) / 2'147'483'648.0;
}

void append(std::vector<std::byte> &out, const std::string_view tag) {
  for (const auto character : tag) out.push_back(static_cast<std::byte>(character));
}

void append(std::vector<std::byte> &out, const std::uint32_t value, const std::size_t width) {
  for (std::size_t index{}; index < width; ++index)
    out.push_back(static_cast<std::byte>((value >> (8U * index)) & 0xFFU));
}

} // namespace

std::string cue_sound_error_text(const CueSoundError &error) {
  return "Could not use this sound because " + error.message + ". " +
         (error.fix.empty() ? "Choose another WAV file." : error.fix);
}

CueClipResult decode_cue_wav(const std::span<const std::byte> bytes) {
  const auto fail = [](const Refusal &refusal) {
    return CueClipResult{CueSoundError{std::string(refusal.message), std::string(refusal.fix)}};
  };
  if (bytes.size() > max_cue_sound_source_bytes)
    return fail({"the WAV file is larger than 16 MiB", "Choose or export a shorter sound."});
  if (bytes.size() < 12 || !has_tag(bytes, 0, "RIFF") || !has_tag(bytes, 8, "WAVE"))
    return fail({"the file is not a WAV file", "Choose a file saved as WAV."});

  std::optional<Format> format;
  std::optional<Bytes> data;
  // The size in the RIFF header is often wrong and says nothing the chunk
  // sizes do not, so only those are checked against the file.
  for (std::size_t offset = 12; !data;) {
    if (bytes.size() - offset < 8) return fail(no_audio);
    const std::size_t size = little_endian(bytes, offset + 4, 4);
    const auto is_format = has_tag(bytes, offset, "fmt ");
    const auto is_data = has_tag(bytes, offset, "data");
    offset += 8;
    if (size > bytes.size() - offset) return fail(cut_off);
    if (is_format) {
      if (format) return fail(damaged_format);
      auto read = read_format(bytes.subspan(offset, size));
      if (const auto *error = std::get_if<Refusal>(&read)) return fail(*error);
      format = std::get<Format>(read);
    } else if (is_data) {
      if (!format) return fail({"the WAV format header is missing", export_again});
      data = bytes.subspan(offset, size);
    }
    // Chunks start on even offsets; a file may end without the padding byte.
    offset = std::min(offset + size + (size & 1U), bytes.size());
  }

  const std::size_t block = static_cast<std::size_t>(format->channels) * format->sample_bytes;
  if (data->empty()) return fail(no_audio);
  if (data->size() % block != 0) return fail(cut_off);
  const auto count = data->size() / block;
  if (count > static_cast<std::size_t>(max_cue_sound_length.count()) * format->rate)
    return fail({"the sound is longer than 5 seconds", "Choose or export a shorter sound."});

  CueClip clip{.sample_rate = format->rate, .frames = {}};
  clip.frames.reserve(count);
  for (std::size_t frame{}; frame < count; ++frame) {
    double sum{};
    for (std::uint32_t channel{}; channel < format->channels; ++channel)
      sum +=
          read_sample(*data, frame * block + std::size_t{channel} * format->sample_bytes, *format);
    if (!std::isfinite(sum)) return fail({"the WAV file contains invalid samples", export_again});
    const auto scaled = std::round(sum / format->channels * sample_scale);
    clip.frames.push_back(
        static_cast<std::int16_t>(std::clamp(scaled, -sample_scale, sample_scale - 1.0)));
  }
  return clip;
}

std::vector<std::byte> encode_cue_wav(const CueClip &clip) {
  const auto data_bytes = static_cast<std::uint32_t>(clip.frames.size() * 2U);
  std::vector<std::byte> out;
  out.reserve(cue_wav_header_bytes + data_bytes);
  append(out, "RIFF");
  append(out, data_bytes + static_cast<std::uint32_t>(cue_wav_header_bytes) - 8U, 4);
  append(out, "WAVEfmt ");
  append(out, 16, 4);
  append(out, pcm_format, 2);
  append(out, 1, 2);
  append(out, clip.sample_rate, 4);
  append(out, clip.sample_rate * 2U, 4);
  append(out, 2, 2);
  append(out, 16, 2);
  append(out, "data");
  append(out, data_bytes, 4);
  for (const auto frame : clip.frames) append(out, static_cast<std::uint16_t>(frame), 2);
  return out;
}

std::optional<CueClip> read_canonical_cue_wav(const std::span<const std::byte> bytes) {
  if (bytes.size() > max_cue_sound_bytes) return std::nullopt;
  auto decoded = decode_cue_wav(bytes);
  auto *clip = std::get_if<CueClip>(&decoded);
  if (clip == nullptr || !std::ranges::equal(encode_cue_wav(*clip), bytes)) return std::nullopt;
  return std::move(*clip);
}

std::vector<std::string> cue_sound_assets(const GameProfile &profile) {
  std::vector<std::string> result;
  for (const auto &cooldown : profile.cooldowns)
    for (const auto &cue : cooldown.cues)
      if (const auto asset = cue_asset(cue);
          !asset.empty() && std::ranges::find(result, asset) == result.end())
        result.emplace_back(asset);
  return result;
}

} // namespace layerc::core
