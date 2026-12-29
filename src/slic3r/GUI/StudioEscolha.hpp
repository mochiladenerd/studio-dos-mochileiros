#ifndef slic3r_GUI_StudioEscolha_hpp_
#define slic3r_GUI_StudioEscolha_hpp_

// 1.12.27 (Hugo, 29/12/2026: "no tema escuro quando seleciono a impressora, não carrega na lista"): a lista do
// sistema (wxChoice) pintava a linha sob a seta de branco com a letra branca no tema escuro. Esta troca o wxChoice
// pela lista do próprio Orca, que segue o tema, mantendo o mesmo jeito de usar: Append, Clear, SetSelection,
// GetSelection e o evento wxEVT_CHOICE.

#include "Widgets/ComboBox.hpp"
#include <wx/arrstr.h>

class StudioEscolha : public ComboBox
{
public:
    StudioEscolha(wxWindow* pai, wxWindowID id, const wxPoint& pos = wxDefaultPosition, const wxSize& tam = wxDefaultSize,
                  const wxArrayString& itens = wxArrayString())
        : ComboBox(pai, id, wxEmptyString, pos, tam, 0, nullptr, wxCB_READONLY)
    {
        for (const auto& s : itens) Append(s);
        Bind(wxEVT_COMBOBOX, [this](wxCommandEvent& e) {
            wxCommandEvent c(wxEVT_CHOICE, GetId());
            c.SetEventObject(this);
            c.SetInt(e.GetInt());
            c.SetString(e.GetString());
            GetEventHandler()->ProcessEvent(c);
        });
    }
};

#endif
