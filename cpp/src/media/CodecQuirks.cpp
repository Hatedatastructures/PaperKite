#include <media/CodecQuirks.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
#include <regex>
#include <sstream>
#include <string>

namespace lr::media
{
    namespace
    {
        [[nodiscard]] auto LowerCopy(std::string Text) -> std::string
        {
            std::ranges::transform(Text, Text.begin(),
                [](unsigned char Ch) { return static_cast<char>(std::tolower(Ch)); });
            return Text;
        }

        [[nodiscard]] auto ExtractStr(const std::string& Obj, const std::string& Key)
            -> std::optional<std::string>
        {
            const std::string Needle = "\"" + Key + "\":\"";
            const auto Pos = Obj.find(Needle);
            if (Pos == std::string::npos)
            {
                return std::nullopt;
            }
            std::string Out;
            for (std::size_t I = Pos + Needle.size(); I < Obj.size(); ++I)
            {
                if (Obj[I] == '\\' && I + 1 < Obj.size())
                {
                    Out.push_back(Obj[++I]);
                    continue;
                }
                if (Obj[I] == '"')
                {
                    return Out;
                }
                Out.push_back(Obj[I]);
            }
            return std::nullopt;
        }

        [[nodiscard]] auto ExtractUint(const std::string& Obj, const std::string& Key) -> unsigned
        {
            const std::string Needle = "\"" + Key + "\":";
            const auto Pos = Obj.find(Needle);
            if (Pos == std::string::npos)
            {
                return 0;
            }
            std::size_t Cur = Pos + Needle.size();
            while (Cur < Obj.size() && (Obj[Cur] == ' ' || Obj[Cur] == '\t'))
            {
                ++Cur;
            }
            unsigned Value = 0;
            while (Cur < Obj.size() && Obj[Cur] >= '0' && Obj[Cur] <= '9')
            {
                Value = Value * 10u + static_cast<unsigned>(Obj[Cur] - '0');
                ++Cur;
            }
            return Value;
        }

        [[nodiscard]] auto ExtractBool(const std::string& Obj, const std::string& Key) -> bool
        {
            return Obj.find("\"" + Key + "\":true") != std::string::npos;
        }
    } // namespace

    auto DefaultCodecQuirks()
        -> std::vector<CodecQuirkRule>
    {
        return {
            {
                "legacy-nvidia-no-hevc-444",
                "(GTX\\s*[6789]\\d\\d|QUADRO\\s*(K|M)\\d+)",
                "any",
                "windows",
                "",
                "hevc",
                true,
                0,
                0,
                60,
                false,
                "老代 NVIDIA GPU (GTX 600–900 / Quadro K/M) 存在 HEVC/4:4:4 硬件限制，已回退 H.264 4:2:0。",
            },
            {
                "legacy-nvidia-no-av1",
                "(GTX\\s*1[06]\\d\\d|RTX\\s*20\\d\\d)",
                "host",
                "windows",
                "",
                "av1",
                false,
                0,
                0,
                0,
                false,
                "该代 GPU 不支持 AV1 硬件编码，已自动切至 H.265 或 H.264。",
            },
            {
                "old-intel-uhd-no-av1-enc",
                "Intel\\(R\\)\\s*(HD|UHD)\\s*Graphics\\s*[4567]\\d\\d",
                "host",
                "windows",
                "",
                "av1",
                true,
                0,
                0,
                0,
                false,
                "Intel HD/UHD 核显不支持 AV1 硬件编码与 4:4:4 直通，已自动降级。",
            },
            {
                "android-tb371fc-cap",
                "",
                "controller",
                "android",
                "TB371FC",
                "av1",
                true,
                2560,
                1600,
                120,
                false,
                "Lenovo TB371FC 解码上限已限制至 2560x1600@120Hz (H.265/H.264)。",
            },
        };
    }

    auto LoadCodecQuirks(const std::filesystem::path& Path)
        -> std::vector<CodecQuirkRule>
    {
        if (!std::filesystem::is_regular_file(Path))
        {
            return DefaultCodecQuirks();
        }
        std::ifstream In(Path);
        std::ostringstream Buf;
        Buf << In.rdbuf();
        const std::string Json = Buf.str();
        const auto ArrStart = Json.find("\"rules\":[");
        if (ArrStart == std::string::npos)
        {
            return DefaultCodecQuirks();
        }
        const auto ArrEnd = Json.find(']', ArrStart);
        if (ArrEnd == std::string::npos)
        {
            return DefaultCodecQuirks();
        }
        std::vector<CodecQuirkRule> Rules;
        std::size_t Cur = ArrStart;
        while (Cur < ArrEnd)
        {
            const auto Open = Json.find('{', Cur);
            if (Open == std::string::npos || Open >= ArrEnd)
            {
                break;
            }
            const auto Close = Json.find('}', Open);
            if (Close == std::string::npos || Close >= ArrEnd)
            {
                break;
            }
            const std::string Obj = Json.substr(Open, Close - Open + 1);
            CodecQuirkRule Rule{};
            Rule.RuleId = ExtractStr(Obj, "ruleId").value_or("unknown");
            Rule.GpuRegex = ExtractStr(Obj, "gpuRegex").value_or("");
            Rule.Role = LowerCopy(ExtractStr(Obj, "role").value_or("any"));
            Rule.Platform = LowerCopy(ExtractStr(Obj, "platform").value_or("any"));
            Rule.DeviceModelRegex = ExtractStr(Obj, "deviceModelRegex").value_or("");
            Rule.DisableCodec = LowerCopy(ExtractStr(Obj, "disableCodec").value_or(""));
            Rule.Disable444 = ExtractBool(Obj, "disable444");
            Rule.MaxWidth = ExtractUint(Obj, "maxWidth");
            Rule.MaxHeight = ExtractUint(Obj, "maxHeight");
            Rule.MaxFps = ExtractUint(Obj, "maxFps");
            Rule.ForceSoftware = ExtractBool(Obj, "forceSoftware");
            Rule.Reason = ExtractStr(Obj, "reason").value_or("");
            Rules.push_back(std::move(Rule));
            Cur = Close + 1;
        }
        return Rules.empty() ? DefaultCodecQuirks() : Rules;
    }

    auto EvaluateCodecQuirks(const QuirkQuery& Query, const std::vector<CodecQuirkRule>& Rules)
        -> QuirkDecision
    {
        QuirkDecision Decision{};
        const auto Role = LowerCopy(Query.Role);
        const auto Platform = LowerCopy(Query.Platform);
        for (const auto& Rule : Rules)
        {
            if (Rule.Platform != "any" && Rule.Platform != Platform)
            {
                continue;
            }
            if (Rule.Role != "any" && Rule.Role != Role)
            {
                continue;
            }
            try
            {
                if (!Rule.GpuRegex.empty() &&
                    !std::regex_search(Query.GpuName,
                        std::regex(Rule.GpuRegex, std::regex_constants::icase)))
                {
                    continue;
                }
                if (!Rule.DeviceModelRegex.empty() &&
                    !std::regex_search(Query.DeviceModel,
                        std::regex(Rule.DeviceModelRegex, std::regex_constants::icase)))
                {
                    continue;
                }
            }
            catch (const std::regex_error&)
            {
                continue;
            }
            if (Rule.DisableCodec == "hevc" || Rule.DisableCodec == "h265")
            {
                Decision.DisableHevc = true;
            }
            else if (Rule.DisableCodec == "av1")
            {
                Decision.DisableAv1 = true;
            }
            if (Rule.Disable444)
            {
                Decision.Disable444 = true;
            }
            if (Rule.ForceSoftware)
            {
                Decision.ForceSoftware = true;
            }
            if (Rule.MaxWidth > 0)
            {
                Decision.MaxWidth = Decision.MaxWidth == 0
                    ? Rule.MaxWidth
                    : std::min(Decision.MaxWidth, Rule.MaxWidth);
            }
            if (Rule.MaxHeight > 0)
            {
                Decision.MaxHeight = Decision.MaxHeight == 0
                    ? Rule.MaxHeight
                    : std::min(Decision.MaxHeight, Rule.MaxHeight);
            }
            if (Rule.MaxFps > 0)
            {
                Decision.MaxFps = Decision.MaxFps == 0
                    ? Rule.MaxFps
                    : std::min(Decision.MaxFps, Rule.MaxFps);
            }
            Decision.MatchedRuleIds.push_back(Rule.RuleId);
            if (!Rule.Reason.empty())
            {
                Decision.Reasons.push_back(Rule.Reason);
            }
        }
        return Decision;
    }

} // namespace lr::media
