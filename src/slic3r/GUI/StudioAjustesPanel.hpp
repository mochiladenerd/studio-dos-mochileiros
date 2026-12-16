#ifndef slic3r_GUI_StudioAjustesPanel_hpp_
#define slic3r_GUI_StudioAjustesPanel_hpp_

#include <wx/panel.h>
#include <wx/sizer.h>

namespace Slic3r { namespace GUI {

// Studio dos Mochileiros (1.12.01, Hugo 04/12/2026): a aba "Mochila de Nerd 3D" (era "Ajuste do Nerd") do processo, depois de "Outros". Lista os
// ajustes do portal (nome, versão, prioridade, "Combina com outros"), liga e desliga ali, mostra o quadro de cada
// configuração trocada (valor do perfil x valor final, de qual ajuste veio e o que perdeu, riscado) e, para a equipe
// (Conta Mestre), o "Mandar de volta ao portal". O estado mora no GUI_App; o painel só desenha e manda os cliques.
class StudioAjustesPanel : public wxPanel
{
public:
    explicit StudioAjustesPanel(wxWindow* parent);
    ~StudioAjustesPanel() override;
    void redesenhar();

private:
    wxBoxSizer* m_sizer { nullptr };
    bool        m_pediu_lista { false };
};

}} // namespace Slic3r::GUI

#endif
