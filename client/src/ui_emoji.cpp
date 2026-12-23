// OpenVChat SDL3 Client — text fields that take emoji, and the window to pick them from.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "ui_emoji.hpp"

#ifdef OPENVCHAT_HAS_IMGUI

#include "emoji.hpp"
#include "text.hpp"

#include <imgui.h>

#include <algorithm>

namespace openvchat {

namespace {

constexpr size_t kLongestLine = 4000;       // bytes; a line on IRC has at most 512, so this is many
constexpr size_t kRecent = 27;

int resize(ImGuiInputTextCallbackData* data, std::string& text) {
    text.resize(static_cast<size_t>(data->BufTextLen));
    data->Buf = text.data();
    return 0;
}

} // namespace

std::string shown(const std::string& text) {
    return emoji::packed(text::valid_utf8(text));
}

int EmojiField::on_edit(ImGuiInputTextCallbackData* data) {
    auto& self = *static_cast<EmojiField*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) return resize(data, self.text_);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit) {
        // A flag or 👩‍🚀 can arrive letter by letter, so everything is looked at anew each time.
        const std::string all(data->Buf, static_cast<size_t>(data->BufTextLen));
        const auto cursor = static_cast<size_t>(data->CursorPos);
        std::string before = emoji::unpacked(all.substr(0, cursor));
        const std::string after = emoji::unpacked(all.substr(cursor));
        if (!before.empty() && before.back() == ':') before = emoji::with_codes_replaced(before);
        const std::string whole = emoji::packed(before + after), rest = emoji::packed(after);
        if (whole == all || whole.size() > kLongestLine) return 0;
        const bool ends_the_same = whole.size() >= rest.size() &&
                                   whole.compare(whole.size() - rest.size(), rest.size(), rest) == 0;
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, whole.data(), whole.data() + whole.size());
        data->CursorPos = static_cast<int>(ends_the_same ? whole.size() - rest.size() : emoji::packed(before).size());
        data->ClearSelection();
        return 0;
    }
    if (self.place_cursor_) {                               // ImGui would select everything
        self.place_cursor_ = false;
        data->CursorPos = std::min(self.cursor_, data->BufTextLen);
        data->ClearSelection();
        if (self.select_) data->SelectAll();
        self.select_ = false;
    }
    self.cursor_ = data->CursorPos;
    return 0;
}

bool EmojiField::draw(const char* id, const char* hint, float right) {
    if (focus_) {
        ImGui::SetKeyboardFocusHere();
        focus_ = false;
        place_cursor_ = true;
    }
    ImGui::SetNextItemWidth(-right);
    ImGui::PushID(life_);
    const bool enter =
        ImGui::InputTextWithHint(id, hint, text_.data(), text_.capacity() + 1,
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackResize |
                                 ImGuiInputTextFlags_CallbackEdit | ImGuiInputTextFlags_CallbackAlways,
                                 on_edit, this);
    active_ = ImGui::IsItemActive();
    ImGui::PopID();
    return enter;
}

std::string EmojiField::text() const {
    return emoji::unpacked(text_);
}

void EmojiField::clear() {
    text_.clear();
    cursor_ = 0;
    if (active_) ++life_;       // ImGui has a copy while someone types, and would put it back; not in a new field
}

std::string EmojiField::take() {
    const std::string out = text();
    clear();
    focus();
    return out;
}

void EmojiField::insert(const std::string& utf8) {
    const std::string piece = shown(utf8);
    if (text_.size() + piece.size() > kLongestLine) return;
    const size_t at = std::min(static_cast<size_t>(std::max(cursor_, 0)), text_.size());
    text_.insert(at, piece);
    cursor_ = static_cast<int>(at + piece.size());
}

void EmojiPicker::pick(const std::string& chars, EmojiField& field, ClientConfig& cfg) {
    field.insert(chars);
    auto& recent = cfg.recent_emoji;
    recent.erase(std::remove(recent.begin(), recent.end(), chars), recent.end());
    recent.insert(recent.begin(), chars);
    if (recent.size() > kRecent) recent.resize(kRecent);
}

bool EmojiPicker::draw(const char* id, EmojiField& field, ClientConfig& cfg) {
    bool changed = false;
    ImGui::PushID(id);
    if (ImGui::Button(shown("🙂").c_str()) || wanted_) ImGui::OpenPopup("emoji");
    wanted_ = false;
    ImGui::SetItemTooltip("Emoji");
    // Above the button and never over it; smaller, or moved to the left, where there is less room.
    const float em = ImGui::GetFontSize();
    const ImVec2 corner = ImGui::GetItemRectMin();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const ImVec2 size(std::min(em * 23.0f, screen.x), std::min(em * 20.0f, std::max(corner.y - em * 0.6f, em * 8.0f)));
    ImGui::SetNextWindowPos(ImVec2(std::clamp(corner.x, 0.0f, screen.x - size.x), corner.y - em * 0.3f - size.y));
    ImGui::SetNextWindowSize(size);

    const bool visible = ImGui::BeginPopup("emoji");
    if (visible) {
        const auto& all = emoji::list();
        const auto toned = [&](const emoji::Entry& e) -> const std::string& {
            const size_t tone = static_cast<size_t>(std::max(cfg.emoji_tone, 0));
            return tone > 0 && tone <= e.tones.size() ? e.tones[tone - 1] : e.chars;
        };

        if (ImGui::IsWindowAppearing()) {
            query_.clear();
            ImGui::SetKeyboardFocusHere();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();    // at once, wherever the keyboard is
        ImGui::SetNextItemWidth(em * 13.0f);
        const bool take_first =
            ImGui::InputTextWithHint("##find", "heart, wave, сердце...", query_.data(), query_.capacity() + 1,
                                     ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EnterReturnsTrue,
                                     [](ImGuiInputTextCallbackData* data) {
                                         return resize(data, *static_cast<std::string*>(data->UserData));
                                     }, &query_);
        for (int tone = 0; tone <= 5; ++tone) {
            ImGui::SameLine(0.0f, tone == 0 ? em * 0.6f : 0.0f);
            static const std::vector<size_t> hand = emoji::search("raised hand");
            if (hand.empty() || all[hand.front()].tones.size() != 5) break;
            const auto& e = all[hand.front()];
            ImGui::PushID(tone);
            if (ImGui::Selectable(shown(tone == 0 ? e.chars : e.tones[static_cast<size_t>(tone - 1)]).c_str(),
                                  cfg.emoji_tone == tone, ImGuiSelectableFlags_NoAutoClosePopups, ImVec2(em * 1.3f, 0))) {
                cfg.emoji_tone = tone;
                changed = true;
            }
            ImGui::PopID();
        }

        // Rows of large ones; `one` gives the text and the name of the n-th.
        const auto grid = [&](const char* name, size_t count, const auto& one) {
            ImGui::BeginChild(name);
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.5f);
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.5f));
            const float side = ImGui::GetFontSize() * 1.45f;
            const float space = ImGui::GetStyle().ItemSpacing.x;
            const size_t across = std::max<size_t>(1, static_cast<size_t>((ImGui::GetContentRegionAvail().x + space) /
                                                                          (side + space)));
            ImGuiListClipper rows;
            rows.Begin(static_cast<int>((count + across - 1) / across));
            while (rows.Step()) {
                for (auto row = static_cast<size_t>(rows.DisplayStart); row < static_cast<size_t>(rows.DisplayEnd); ++row) {
                    for (size_t i = row * across; i < std::min(count, (row + 1) * across); ++i) {
                        const auto [chars, words] = one(i);
                        if (i > row * across) ImGui::SameLine();
                        ImGui::PushID(static_cast<int>(i));
                        if (ImGui::Selectable(shown(chars).c_str(), false, ImGuiSelectableFlags_NoAutoClosePopups,
                                              ImVec2(side, side))) {
                            pick(chars, field, cfg);
                            changed = true;
                        }
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase / 1.5f);
                            ImGui::SetTooltip("%s", words.c_str());
                            ImGui::PopFont();
                        }
                        ImGui::PopID();
                    }
                }
            }
            ImGui::PopStyleVar();
            ImGui::PopFont();
            ImGui::EndChild();
        };
        const auto entry = [&](size_t i) {
            const auto& e = all[i];
            return std::make_pair(toned(e), e.codes.empty() ? e.name : e.name + "  :" + e.codes.front() + ":");
        };

        if (query_.find_first_not_of(' ') != std::string::npos) {
            if (query_ != found_for_) {
                found_ = emoji::search(query_);
                found_for_ = query_;
            }
            if (found_.empty()) ImGui::TextDisabled("There is no emoji for that.");
            else grid("found", found_.size(), [&](size_t i) { return entry(found_[i]); });
            if (take_first && !found_.empty()) {
                pick(toned(all[found_.front()]), field, cfg);
                changed = true;
                ImGui::CloseCurrentPopup();
            }
        } else if (ImGui::BeginTabBar("groups", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (!cfg.recent_emoji.empty()) {
                const bool selected = ImGui::BeginTabItem(shown("🕒").c_str());
                ImGui::SetItemTooltip("Recent");
                if (selected) {
                    const std::vector<std::string> recent = cfg.recent_emoji;       // picking changes the order
                    grid("recent", recent.size(), [&](size_t i) { return std::make_pair(recent[i], emoji::spoken(recent[i])); });
                    ImGui::EndTabItem();
                }
            }
            for (size_t group = 0, first = 0; group < emoji::groups().size(); ++group) {
                size_t end = first;
                while (end < all.size() && all[end].group == group) ++end;
                if (first == end) continue;
                const bool selected = ImGui::BeginTabItem((shown(all[first].chars) + "###" + emoji::groups()[group]).c_str());
                ImGui::SetItemTooltip("%s", emoji::groups()[group].c_str());
                if (selected) {
                    grid("all", end - first, [&](size_t i) { return entry(first + i); });
                    ImGui::EndTabItem();
                }
                first = end;
            }
            ImGui::EndTabBar();
        }
        ImGui::EndPopup();
    }
    if (open_ && !visible) field.focus();                   // on with the text
    open_ = visible;
    ImGui::PopID();
    return changed;
}

} // namespace openvchat

#endif // OPENVCHAT_HAS_IMGUI
