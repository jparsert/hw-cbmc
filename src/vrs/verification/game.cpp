// Explicit Mealy safety games over the monitored reference AIG.
#include <boost/json.hpp>

#include <fstream>
#include <iostream>
#include <map>
#include <queue>
#include <set>
#include <sstream>
namespace
{
namespace j = boost::json;
using namespace std;
void require(bool ok)
{
  if(!ok)
    throw runtime_error("invalid or oversized reference AIG");
}
struct edget
{
  int next, input;
  vector<bool> hits;
};
using grapht = map<int, map<int, vector<edget>>>;

set<int> region(const grapht &graph, bool adversarial)
{
  using keyt = pair<int, int>;
  map<keyt, size_t> left;
  map<int, vector<keyt>> reverse;
  set<int> winning;
  queue<int> losing;
  for(auto &[s, moves] : graph)
  {
    winning.insert(s);
    for(auto &[env, edges] : moves)
    {
      keyt key{s, adversarial ? env : 0};
      left[key] += edges.size();
      for(auto &e : edges)
        reverse[e.next].push_back(key);
    }
  }
  for(auto &[key, n] : left)
    if(!n)
      losing.push(key.first);
  while(!losing.empty())
  {
    int s = losing.front();
    losing.pop();
    if(winning.erase(s))
      for(auto key : reverse[s])
        if(--left[key] == 0)
          losing.push(key.first);
  }
  return winning;
}

vector<int> row(istream &in)
{
  string line;
  getline(in, line);
  istringstream ss(line);
  vector<int> out;
  int x;
  while(ss >> x)
  {
    require(x >= 0);
    out.push_back(x);
  }
  require(ss.eof() && !out.empty());
  return out;
}

void solve()
{
  ifstream settings("game.json"), in("reference.aag");
  auto conf = j::parse(settings).as_object();
  auto top = j::value_to<string>(conf.at("top"));
  auto controls = j::value_to<set<string>>(conf.at("controls"));
  auto expected = j::value_to<set<string>>(conf.at("pins"));
  auto reset = j::value_to<string>(conf.at("reset"));
  string fmt;
  in >> fmt;
  auto h = row(in);
  require(fmt == "aag" && h.size() >= 6);
  int m = h[0], ni = h[1], nl = h[2], no = h[3], na = h[4], nb = h[5];
  for(size_t i = 6; i < h.size(); ++i)
    require(!h[i]);
  require(
    ni <= 18 && nl <= 18 && ni + nl <= conf.at("limit").as_int64() &&
    nb == 1 + conf.at("goals").as_int64() && na < 8000000 &&
    (1LL << (ni + nl)) * (na + 1) <= 8000000 && m == ni + nl + na);
  vector<int> inputs, latches, next, bad;
  set<int> initial{0}, known{0};
  auto define = [&](int x)
  { require(!(x & 1) && x / 2 <= m && known.insert(x / 2).second); };
  for(int i = 0; i < ni; i++)
  {
    int x = row(in).at(0);
    define(x);
    inputs.push_back(x);
  }
  for(int i = 0; i < nl; i++)
  {
    auto r = row(in);
    define(r.at(0));
    latches.push_back(r[0]);
    next.push_back(r.at(1));
    int init = r.size() == 3 ? r[2] : 0;
    require(r.size() <= 3 && (init <= 1 || init == r[0]));
    if(init)
    {
      auto copy = initial;
      if(init == 1)
        initial.clear();
      for(int s : copy)
        initial.insert(s | (1 << i));
    }
  }
  for(int i = 0; i < no; i++)
    row(in);
  for(int i = 0; i < nb; i++)
    bad.push_back(row(in).at(0));
  vector<vector<int>> gates;
  for(int i = 0; i < na; i++)
  {
    auto r = row(in);
    require(r.size() == 3 && known.count(r[1] / 2) && known.count(r[2] / 2));
    define(r[0]);
    gates.push_back(r);
  }
  string k, v;
  map<string, string> names;
  while(in >> k && k != "c" && in >> v)
    names[k] = v;
  string prefix = "Verilog::$root." + top + ".";
  vector<string> pins;
  int ctl = 0, rst = 0;
  for(int i = 0; i < ni; i++)
  {
    string name = names.at("i" + to_string(i));
    require(name.find(prefix) == 0);
    string pin = name.substr(prefix.size());
    require(expected.erase(pin));
    pins.push_back(pin);
    if(controls.count(pin.substr(0, pin.find('['))))
      ctl |= 1 << i;
    if(pin == reset + "[0]")
      rst = 1 << i;
  }
  require(expected.empty() && rst);
  map<string, int> props;
  for(int i = 0; i < nb; i++)
    props[names.at("b" + to_string(i))] = bad[i];
  int violation = props.at(prefix + "vrs_safe");
  vector<int> goals;
  for(int i = 0; i < nb - 1; i++)
    goals.push_back(props.at(prefix + "vrs_hit" + to_string(i)));
  vector<int> values(m + 1);
  auto bit = [&](int x) { return values.at(x / 2) ^ (x & 1); };
  auto step = [&](int s, int u)
  {
    for(int i = 0; i < ni; i++)
      values[inputs[i] / 2] = (u >> i) & 1;
    for(int i = 0; i < nl; i++)
      values[latches[i] / 2] = (s >> i) & 1;
    for(auto &g : gates)
      values[g[0] / 2] = bit(g[1]) & bit(g[2]);
    int t = 0;
    for(int i = 0; i < nl; i++)
      t |= bit(next[i]) << i;
    return t;
  };
  set<int> starts;
  for(int s : initial)
    for(int u = 0; u < (1 << ni); u++)
      starts.insert(
        step(s, conf.at("active_low").as_bool() ? (u & ~rst) : (u | rst)));
  grapht graph;
  queue<int> todo;
  for(int s : starts)
    todo.push(s);
  while(!todo.empty())
  {
    int s = todo.front();
    todo.pop();
    if(graph.count(s))
      continue;
    for(int u = 0; u < (1 << ni); u++)
    {
      auto &choices = graph[s][u & ~ctl];
      int t = step(s, u);
      if(bit(violation))
        continue;
      edget e{t, u, {}};
      for(int g : goals)
        e.hits.push_back(bit(g));
      choices.push_back(e);
      if(!graph.count(t))
        todo.push(t);
    }
  }
  auto viable = region(graph, false), winning = region(graph, true);
  bool consistent = false, realizable = true;
  for(int s : starts)
  {
    consistent |= viable.count(s);
    if(winning.count(s))
      todo.push(s);
    else
      realizable = false;
  }
  j::object strategy;
  vector<int> hits(goals.size());
  while(!todo.empty())
  {
    int s = todo.front();
    todo.pop();
    if(strategy.contains(to_string(s)))
      continue;
    auto &moves = strategy[to_string(s)].emplace_object();
    for(auto &[env, edges] : graph[s])
    {
      auto &actions = moves[to_string(env)].emplace_array();
      for(auto &e : edges)
        if(winning.count(e.next))
        {
          actions.push_back(e.input & ctl);
          todo.push(e.next);
          for(size_t i = 0; i < hits.size(); i++)
            hits[i] |= e.hits[i];
        }
    }
  }
  j::array covers;
  for(int hit : hits)
    covers.push_back(bool(hit));
  j::object result = {
    {"consistent", consistent},
    {"realizable", realizable},
    {"covers", covers},
    {"winning", j::value_from(winning)},
    {"viable", j::value_from(viable)},
    {"starts", j::value_from(starts)},
    {"control_mask", ctl},
    {"input_order_lsb_first", j::value_from(pins)},
    {"state_order_lsb_first", j::value_from(latches)},
    {"permissive_strategy", strategy}};
  cout << result << '\n';
}
} // namespace
int run_game()
{
  try
  {
    solve();
    return 0;
  }
  catch(const std::exception &e)
  {
    std::cerr << e.what() << '\n';
    return 2;
  }
}
