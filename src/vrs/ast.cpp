#include "ast.h"

#include <util/message.h>

#include <ebmc/ebmc_error.h>
#include <verilog/verilog_parser.h>

#include <algorithm>
#include <charconv>
#include <sstream>
namespace vrs
{
using namespace std;
string identifier(const exprt &e)
{
  return e.id() == ID_verilog_identifier ? id2string(e.get(ID_base_name))
                                         : string{};
}
exprt literal(std::uint64_t n)
{
  exprt e(ID_constant);
  e.set(ID_value, to_string(n));
  return e;
}
exprt resized(exprt decl, unsigned width)
{
  decl.type().add(ID_range).get_sub().at(0) = literal(width - 1);
  return decl;
}
bool simple_arm(const exprt &e)
{
  return e.id() == ID_verilog_identifier || e.id() == ID_constant ||
         (e.id() == ID_bitnot && simple_arm(e.operands().at(0)));
}
const exprt *assignment(const exprt &item)
{
  if(item.id() != ID_continuous_assign || item.operands().size() != 1)
    return nullptr;
  auto &eq = item.operands().front();
  if(eq.operands().size() != 2 || identifier(eq.operands()[0]).empty())
    return nullptr;
  return &eq.operands()[1];
}

static void expression(ostream &out, const irept &e)
{
  if(e.id() == ID_constant)
    out << e.get(ID_value);
  else if(e.id() == ID_verilog_identifier)
    out << e.get(ID_base_name);
  else if(e.id() == ID_verilog_logical_equality || e.id() == ID_le)
  {
    expression(out, e.get_sub().at(0));
    out << (e.id() == ID_le ? " <= " : " == ");
    expression(out, e.get_sub().at(1));
  }
  else if(
    e.id() == ID_verilog_bit_select ||
    e.id() == ID_verilog_non_indexed_part_select)
  {
    expression(out, e.get_sub().at(0));
    out << '[';
    expression(out, e.get_sub().at(1));
    if(e.get_sub().size() == 3)
    {
      out << ':';
      expression(out, e.get_sub().at(2));
    }
    out << ']';
  }
  else if(e.id() == ID_not)
  {
    out << '!';
    expression(out, e.get_sub().at(0));
  }
  else if(e.id() == ID_bitnot)
  {
    out << '~';
    expression(out, e.get_sub().at(0));
  }
  else if(e.id() == ID_shl || e.id() == ID_plus)
  {
    if(e.id() == ID_shl)
      out << '(';
    expression(out, e.get_sub().at(0));
    out << (e.id() == ID_shl ? " << " : " + ");
    expression(out, e.get_sub().at(1));
    if(e.id() == ID_shl)
      out << ')';
  }
  else
    throw ebmc_errort{} << "Cannot emit AST node " << e.id();
}

string emit_expr(const exprt &e)
{
  ostringstream out;
  expression(out, e);
  return out.str();
}

exprt parse_expr(const string &source, message_handlert &handler)
{
  istringstream input(source);
  verilog_scopest scopes;
  verilog_parsert parser(default_sv_standard, scopes, handler);
  parser.in = &input;
  parser.grammar = verilog_parsert::EXPRESSION;
  verilog_scanner_init();
  if(parser.parse())
    throw invalid_argument("predicate syntax");
  return std::move(parser.parse_tree.expr);
}

optional<pair<string, uint64_t>> range_hint(const string &source)
{
  null_message_handlert messages;
  auto e = parse_expr(source, messages);
  if(e.id() != ID_lt && e.id() != ID_le)
    return {};
  auto name = identifier(e.operands()[0]);
  auto &rhs = e.operands()[1];
  if(name.empty() || rhs.id() != ID_constant)
    return {};
  const auto &digits = id2string(rhs.get(ID_value));
  auto end = digits.data() + digits.size();
  uint64_t value = 0;
  auto parsed = from_chars(digits.data(), end, value);
  if(
    parsed.ec != errc{} || parsed.ptr != end || (e.id() == ID_lt && value == 0))
    return {};
  return make_pair(name, value - (e.id() == ID_lt));
}

emittert::emittert(const itemst &items, const sourcet &source) : items(items)
{
  istringstream input(source.text);
  verilog_preprocessor_tokenizert lexer(input, true);
  map<size_t, vector<size_t>> lines;
  while(!lexer.eof())
  {
    auto line = lexer.line_no();
    auto &tok = lexer.next_token();
    if(!tok.is_ws() && tok.kind != token::COMMENT)
      lines[line].push_back(tokens.size());
    tokens.push_back(tok);
  }
  // EBMC tracks logical lines, not columns. Only bind items with an
  // unambiguous token anchor in the original file. Never edit expansions.
  for(size_t id = 0; id < items.size(); ++id)
  {
    const auto &item = items[id];
    auto &loc = item.source_location();
    if(id2string(loc.get_file()) != source.path || loc.get_line().empty())
      continue;
    auto &line = lines[stoul(id2string(loc.get_line()))];
    if(line.empty())
      continue;
    bool decl = item.id() == ID_decl && item.operands().size() == 1;
    bool assign = assignment(item) != nullptr;
    bool driver =
      item.id() == ID_verilog_always || item.id() == ID_verilog_always_ff;
    if(!decl && !assign && !driver)
      continue;
    auto anchor = [&](size_t k)
    {
      auto &s = tokens[k].text;
      return decl     ? (s == "reg" || s == "logic")
             : assign ? s == "assign"
                      : (s == "always" || s == "always_ff");
    };
    if(count_if(line.begin(), line.end(), anchor) != 1)
      continue;
    auto start = *find_if(line.begin(), line.end(), anchor);
    size_t end = start;
    unsigned statements = 1;
    if(driver && item.operands().size() == 1)
    {
      auto &body = item.operands()[0];
      if(body.id() != ID_event_guard || body.operands().size() != 2)
        continue;
      auto &stmt = body.operands()[1];
      if(stmt.id() == ID_if && stmt.operands().size() == 3)
        statements = 2;
      else if(stmt.id() != ID_verilog_non_blocking_assign)
        continue;
    }
    while(end < tokens.size() && statements)
    {
      if(tokens[end] == '`')
        break;
      if(tokens[end] == ';')
        --statements;
      ++end;
    }
    if(statements)
      continue;
    if(decl || assign)
    {
      auto name = decl ? item.operands()[0].get(ID_base_name)
                       : item.operands()[0].operands()[0].get(ID_base_name);
      if(
        none_of(
          tokens.begin() + start,
          tokens.begin() + end,
          [&](auto &t)
          { return t.is_identifier() && t.text == id2string(name); }))
        continue;
    }
    spans[id] = {start, end};
  }
}

string emittert::render(const edits_t &edits) const
{
  ostringstream out;
  size_t cursor = 0;
  auto copy_to = [&](size_t limit)
  {
    while(cursor < limit)
      out << tokens.at(cursor++);
  };
  for(auto &[id, item] : edits)
  {
    auto [start, end] = spans.at(id);
    if(start < cursor)
      throw ebmc_errort{} << "Overlapping module items";
    copy_to(start);
    if(item.id() == ID_decl)
    {
      auto &decl = item.operands().at(0);
      if(item.get(ID_class) == ID_wire)
      {
        out << "wire [";
        expression(out, item.type().find(ID_range).get_sub().at(0));
        out << ":0] " << decl.get(ID_base_name) << " = ";
        expression(out, decl.find(ID_value));
        out << ';';
      }
      else
      {
        bool packed = item.type() != items[id].type();
        auto &type = packed ? item.type() : decl.type();
        auto &range = type.find(ID_range).get_sub();
        // A changed dimension is printed from its AST, including both
        // bounds. Nested selects and ternaries in the old expression do
        // not delimit the new dimension.
        if(!packed)
        {
          while(cursor < end &&
                !(tokens[cursor].is_identifier() &&
                  tokens[cursor].text == id2string(decl.get(ID_base_name))))
            out << tokens[cursor++];
        }
        while(cursor < end && tokens[cursor] != '[')
          out << tokens[cursor++];
        if(cursor == end)
          throw ebmc_errort{} << "Unmapped dimension";
        size_t depth = 0;
        do
        {
          if(tokens[cursor] == '[')
            ++depth;
          if(tokens[cursor] == ']')
            --depth;
          ++cursor;
        } while(cursor < end && depth);
        if(depth)
          throw ebmc_errort{} << "Unmapped bound";
        out << '[';
        expression(out, range.at(0));
        out << ':';
        expression(out, range.at(1));
        out << ']';
        copy_to(end);
      }
    }
    else if(auto rhs = assignment(item))
    {
      out << "assign " << identifier(item.operands()[0].operands()[0]) << " = ";
      expression(out, *rhs);
      out << ';';
    }
    else if(!item.is_nil())
      throw ebmc_errort{} << "Unsupported module item";
    cursor = end;
  }
  copy_to(tokens.size());
  return out.str();
}
} // namespace vrs
