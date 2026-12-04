#ifndef slic3r_GUI_StudioLoteDialog_hpp_
#define slic3r_GUI_StudioLoteDialog_hpp_

#include <string>
#include <utility>

class wxWindow;

namespace Slic3r { namespace GUI {

// Studio dos Mochileiros (1.12.01, Hugo 04/12/2026: "vão existir muitos lotes"): a janelinha do "Enviar para um
// lote...". Busca no alto (filtra enquanto digita, sem acento e sem maiúsculas) e os lotes abertos da Fila da Farm,
// os mais recentes primeiro (a ordem do portal). Devolve true e o (id, nome) escolhido; false se cancelou.
bool studio_escolher_lote(wxWindow* pai, std::pair<std::string, std::string>& escolhido);

}} // namespace Slic3r::GUI

#endif
