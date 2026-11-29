#include "ui/journal_text.hpp"

#include <vector>

#include "clsmes.hpp"
#include "gameutil.hpp"
#include "item/framework.hpp"
#include "item/host.hpp"
#include "itemdata.hpp"
#include "localize/localize.hpp"
#include "main.hpp"
#include "savedata.hpp"
#include "text/gametext.hpp"

namespace dc::ui::journal_text {

std::string PartyName(int chara) {
    const s16 *name = game::SaveData != nullptr && chara >= 0 && chara < 6 ? game::SaveData->GetCharaName(chara) : nullptr;
    if (name == nullptr) {
        return {};
    }
    std::vector<s16> codes;
    for (int i = 0; i < 11 && name[i] != 0; i++) {
        codes.push_back(static_cast<s16>(game::NameRegistCodeJtoE(static_cast<u16>(name[i]) - 1)));
    }
    codes.push_back(game::MES_CODE_END);
    return text::GameTextDecode(codes.data());
}

std::string ItemName(int number) {
    if (number < 0) {
        return {};
    }
    if (const item::ItemText *custom = item::CustomText(number, localize::LocalizeLanguageFile()); custom != nullptr) {
        return custom->name;
    }
    return text::GameTextMessage(game::SystemMes, game::GetCommonItemDataSystemMsg(number));
}

} // namespace dc::ui::journal_text
