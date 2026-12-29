#pragma once
// Studio dos Mochileiros 1.12.23: tema escuro nas telas da Mochila de Nerd.
// As telas do Orca trocam as cores pela tabela do StateColor (só as cores exatas da tabela). As nossas usam cores
// próprias (branco, creme, cinza claro, letra #222...) que a tabela não conhece e ficavam claras no escuro.
// studio_tema() passa por toda a janela depois de montada e troca cada cor pela luminosidade:
//   fundo claro -> cartão escuro do Orca; letra escura -> letra clara; cinza médio -> cinza de apoio.
// Cor viva (laranja, verde, vermelho) e os botões do Orca (que têm o tema próprio) ficam como estão.
#include <wx/window.h>
#include <wx/button.h>
#include <wx/time.h>
#include <memory>
#include <algorithm>
#include "GUI_App.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/StateColor.hpp"

namespace Slic3r { namespace GUI {

inline double studio_luz(const wxColour& c) { return (0.299 * c.Red() + 0.587 * c.Green() + 0.114 * c.Blue()) / 255.0; }
inline bool studio_viva(const wxColour& c)
{
    const int mx = std::max({c.Red(), c.Green(), c.Blue()}), mn = std::min({c.Red(), c.Green(), c.Blue()});
    return mx - mn > 70;
}

// A cor de fundo no tema atual.
inline wxColour studio_fundo(const wxColour& c)
{
    if (!GUI_App::dark_mode() || !c.IsOk()) return c;
    const wxColour orca = StateColor::darkModeColorFor(c);
    if (orca != c) return orca;
    if (studio_viva(c) && studio_luz(c) < 0.85) return c;   // laranja, verde: ficam
    const double l = studio_luz(c);
    if (l >= 0.99) return wxColour(0x2D, 0x2D, 0x31);           // branco: fundo da janela
    if (l >= 0.80) return wxColour(0x36, 0x36, 0x3C);           // creme, cinza claro: cartão
    if (l >= 0.60) return wxColour(0x4C, 0x4C, 0x55);           // borda, separador
    return c;
}

// A cor da letra no tema atual.
inline wxColour studio_letra(const wxColour& c)
{
    if (!GUI_App::dark_mode() || !c.IsOk()) return c;
    const double l = studio_luz(c);
    if (studio_viva(c)) return l < 0.45 ? wxColour(std::min(255, c.Red() + 70), std::min(255, c.Green() + 70), std::min(255, c.Blue() + 70)) : c;
    if (l < 0.35) return wxColour(0xEF, 0xEF, 0xF0);            // letra escura
    if (l < 0.70) return wxColour(0xB3, 0xB3, 0xB5);            // letra de apoio
    return c;                                                   // letra clara (branco no botão laranja)
}

inline void studio_tema(wxWindow* w)
{
    if (!w || !GUI_App::dark_mode()) return;
    if (dynamic_cast<Button*>(w)) return;   // o botão do Orca já segue o tema
    if (dynamic_cast<ComboBox*>(w)) return;   // a lista do Orca também (1.12.27)
    // 1.12.24 (Hugo, 24/12/2026): o botão do sistema ficava branco com a letra clara; sem cor viva, vira cinza escuro
    if (auto* b = dynamic_cast<wxButton*>(w)) {
        if (!studio_viva(b->GetBackgroundColour())) {
            const wxColour fundo(0x4C, 0x4C, 0x55), letra(0xEF, 0xEF, 0xF0);
            if (b->GetBackgroundColour() != fundo) { b->SetBackgroundColour(fundo); b->Refresh(); }
            if (b->GetForegroundColour() != letra) { b->SetForegroundColour(letra); b->Refresh(); }
        }
        return;
    }
    if (w->UseBgCol()) {
        const wxColour c = w->GetBackgroundColour(), n = studio_fundo(c);
        if (n != c) { w->SetBackgroundColour(n); w->Refresh(); }
    }
    if (w->UseForegroundColour()) {
        const wxColour c = w->GetForegroundColour(), n = studio_letra(c);
        if (n != c) { w->SetForegroundColour(n); w->Refresh(); }
    }
    for (wxWindow* f : w->GetChildren()) studio_tema(f);
}

// Para as telas que se refazem (listas, cartões): confere de novo quando o Studio fica parado, no máximo a cada
// 0,4 s. Só no tema escuro; no claro não faz nada.
inline void studio_tema_vivo(wxWindow* w)
{
    if (!w) return;
    studio_tema(w);
    auto ultimo = std::make_shared<wxLongLong>(0);
    w->Bind(wxEVT_IDLE, [w, ultimo](wxIdleEvent& e) {
        e.Skip();
        if (!GUI_App::dark_mode()) return;
        const wxLongLong agora = wxGetLocalTimeMillis();
        if (agora - *ultimo < 400) return;
        *ultimo = agora;
        studio_tema(w);
    });
}

}} // namespace Slic3r::GUI
