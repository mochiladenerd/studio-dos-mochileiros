#include "StudioTema.hpp"
#include "StudioLoteDialog.hpp"

#include <vector>

#include <wx/listbox.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/statline.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>

#include "GUI_App.hpp"
#include "GUI_Utils.hpp"
#include "I18N.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"

namespace Slic3r { namespace GUI {

namespace {

wxString tx(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

// "Lote Ção" e "lote cao" são o mesmo na busca: sem acento e em minúscula.
wxString sem_acento(const wxString& s)
{
    static const wxString com = wxString::FromUTF8("áàâãäéèêëíìîïóòôõöúùûüçñÁÀÂÃÄÉÈÊËÍÌÎÏÓÒÔÕÖÚÙÛÜÇÑ");
    static const wxString sem = wxString::FromUTF8("aaaaaeeeeiiiiooooouuuucnaaaaaeeeeiiiiooooouuuucn");
    wxString r = s.Lower();
    for (size_t i = 0; i < r.length(); ++i) {
        const int k = com.Find(r[i]);
        if (k != wxNOT_FOUND) r[i] = sem[k];
    }
    return r;
}

class LoteDialog : public DPIDialog
{
public:
    explicit LoteDialog(wxWindow* pai)
        : DPIDialog(pai, wxID_ANY, tx("Enviar para um lote"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    {
        SetBackgroundColour(*wxWHITE);
        const int b = FromDIP(12);
        auto* topo = new wxBoxSizer(wxVERTICAL);
        auto* titulo = new wxStaticText(this, wxID_ANY, tx("Escolha o lote aberto da Fila da Farm"));
        titulo->SetFont(Label::Head_14);
        topo->Add(titulo, 0, wxLEFT | wxRIGHT | wxTOP, b);
        topo->Add(new wxStaticLine(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b);
        m_busca = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(460), -1));
        m_busca->SetHint(tx("Buscar pelo nome do lote"));
        m_busca->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { filtrar(); });
        topo->Add(m_busca, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b);
        m_lista = new wxListBox(this, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(460), FromDIP(300)));
        m_lista->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { m_salvar->Enable(m_lista->GetSelection() != wxNOT_FOUND); });
        m_lista->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { escolher(); });
        topo->Add(m_lista, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
        m_recado = new wxStaticText(this, wxID_ANY, tx("Buscando os lotes abertos..."));
        m_recado->SetForegroundColour(wxColour(140, 140, 140));
        topo->Add(m_recado, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
        topo->Add(new wxStaticLine(this), 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, b);
        // Padrão de modal da casa: botões à esquerda, o de confirmar primeiro.
        auto* botoes = new wxBoxSizer(wxHORIZONTAL);
        m_salvar = new Button(this, tx("Escolher"));
        m_salvar->SetStyle(ButtonStyle::Confirm, ButtonType::Choice);
        m_salvar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { escolher(); });
        m_salvar->Disable();
        auto* cancelar = new Button(this, _L("Cancel"));
        cancelar->SetStyle(ButtonStyle::Regular, ButtonType::Choice);
        cancelar->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        botoes->Add(m_salvar, 0, wxRIGHT, FromDIP(8));
        botoes->Add(cancelar, 0);
        topo->Add(botoes, 0, wxALL, b);
        SetSizer(topo);
        Layout();
        Fit();
        CentreOnParent();
        wxGetApp().UpdateDlgDarkUI(this); studio_tema_vivo(this);
        m_busca->SetFocus();

        wxWeakRef<LoteDialog> eu(this);
        wxGetApp().studio_lotes_da_farm([eu](std::vector<std::pair<std::string, std::string>> lotes) {
            if (!eu) return;
            eu->m_lotes   = std::move(lotes);
            eu->m_chegou  = true;
            eu->filtrar();
        });
    }

    std::pair<std::string, std::string> escolhido;

protected:
    void on_dpi_changed(const wxRect&) override { Layout(); }

private:
    void filtrar()
    {
        const wxString busca = sem_acento(m_busca->GetValue().Trim().Trim(false));
        m_lista->Clear();
        m_visiveis.clear();
        for (size_t i = 0; i < m_lotes.size(); ++i)
            if (busca.empty() || sem_acento(tx(m_lotes[i].second)).Contains(busca)) {
                m_lista->Append(tx(m_lotes[i].second));
                m_visiveis.push_back((int) i);
            }
        if (!m_visiveis.empty()) m_lista->SetSelection(0);
        m_salvar->Enable(!m_visiveis.empty());
        m_recado->SetLabel(!m_chegou ? tx("Buscando os lotes abertos...")
                           : m_lotes.empty() ? tx("Não há lote aberto na Fila da Farm. Use Criar um novo lote...")
                           : m_visiveis.empty() ? tx("Nenhum lote com esse nome.")
                           : tx(std::to_string(m_visiveis.size()) + (m_visiveis.size() == 1 ? " lote" : " lotes") + ", os mais recentes primeiro"));
    }

    void escolher()
    {
        const int sel = m_lista->GetSelection();
        if (sel == wxNOT_FOUND || sel >= (int) m_visiveis.size()) return;
        escolhido = m_lotes[m_visiveis[sel]];
        EndModal(wxID_OK);
    }

    wxTextCtrl*  m_busca { nullptr };
    wxListBox*   m_lista { nullptr };
    wxStaticText* m_recado { nullptr };
    Button*      m_salvar { nullptr };
    std::vector<std::pair<std::string, std::string>> m_lotes;
    std::vector<int> m_visiveis;
    bool         m_chegou { false };
};

} // namespace

bool studio_escolher_lote(wxWindow* pai, std::pair<std::string, std::string>& escolhido)
{
    LoteDialog dlg(pai);
    if (dlg.ShowModal() != wxID_OK || dlg.escolhido.first.empty())
        return false;
    escolhido = dlg.escolhido;
    return true;
}

}} // namespace Slic3r::GUI
