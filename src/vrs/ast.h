#ifndef VRS_AST_H
#define VRS_AST_H
#include <verilog/verilog_expr.h>
#include <verilog/verilog_preprocessor_tokenizer.h>

#include "proposals.h"

#include <cstdint>
#include <optional>

class message_handlert;
namespace vrs
{
using itemst = verilog_module_sourcet::module_itemst;
using edits_t = std::map<std::size_t, exprt>;

// A lossless token emitter. Only the output boundary sees trivia. All
// recognizers, edits and conflict checks use EBMC nodes and item identities.
class emittert
{
  using token = verilog_preprocessor_token_sourcet::tokent;
  const itemst &items;
  std::vector<token> tokens;
  std::map<std::size_t, std::pair<std::size_t, std::size_t>> spans;

public:
  emittert(const itemst &, const sourcet &);
  bool mapped(std::size_t id) const
  {
    return spans.count(id) != 0;
  }
  std::string render(const edits_t &) const;
};
std::string identifier(const exprt &);
exprt literal(std::uint64_t);
std::string emit_expr(const exprt &);
exprt parse_expr(const std::string &, message_handlert &);
std::optional<std::pair<std::string, std::uint64_t>>
range_hint(const std::string &);
inline exprt equal(exprt lhs, exprt rhs)
{
  return binary_exprt(
    std::move(lhs), ID_verilog_logical_equality, std::move(rhs), typet{});
}
inline exprt upper_bound(const std::string &name, std::uint64_t n)
{
  return binary_exprt(
    verilog_identifier_exprt(name), ID_le, literal(n), typet{});
}
exprt resized(exprt, unsigned);
bool simple_arm(const exprt &);
const exprt *assignment(const exprt &);
struct ringt
{
  std::size_t item;
  unsigned depth;
  std::string memory, count, rd, wr;
};
std::vector<ringt> rings(const itemst &);
} // namespace vrs
#endif
