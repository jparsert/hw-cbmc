/*******************************************************************\

Module: VRS proposal dispatch and offline model access

\*******************************************************************/
#include "ast.h"

#include <util/cmdline.h>
#include <util/json.h>
#include <ebmc/ebmc_error.h>

#include <fstream>
#include <iostream>
#include <sstream>

namespace vrs
{
static std::string read_file(const std::string &path)
{
  std::ifstream input(path);
  std::ostringstream text;
  if(!input || !(text << input.rdbuf()) || input.bad())
    throw ebmc_errort{} << "Unreadable or empty file " << path;
  return text.str();
}

class offline_modelt : public modelt
{
public:
  explicit offline_modelt(const std::string &response) : response(response)
  {
  }

  replyt request(const std::string &prompt) override
  {
    if(response.empty())
      return {true, prompt};
    return {false, read_file(response)};
  }

private:
  std::string response;
};

std::string design_prompt(const contextt &context)
{
  std::string prompt = "Reference top " + context.top + "\n";
  prompt +=
    "Optimization target instance " + context.target +
    "\nPreserve the surrounding design and every other instance of the same "
    "module. Keep the full top as the observation boundary.\n";
  for(const auto &file : context.sources)
    prompt += "\nSource " + file.path + "\n" + file.text + "\n";
  return prompt;
}

void list_modules()
{
  for(const auto &entry : transformationt::modules())
    std::cout << "transform " << entry.first << '\n';
  for(const auto &entry : assumptiont::modules())
    std::cout << "assume " << entry.first << '\n';
}

template <typename Module, typename Input>
static auto run(const std::string &name, const Input &input)
{
  const auto &registry = Module::modules();
  if(registry.count(name) != 1)
    throw ebmc_errort{} << "Unknown or duplicate module " << name;
  return registry.find(name)->second(input);
}

void propose(
  const cmdlinet &cmdline,
  const verilog_rtlt &rtl,
  const symbol_tablet &symbols,
  const verilog_module_sourcet &module)
{
  std::vector<sourcet> sources;
  for(const auto &path : cmdline.args)
    sources.push_back({path, read_file(path)});
  offline_modelt model(cmdline.get_value("response"));
  const auto top = cmdline.get_value("top");
  const auto target =
    cmdline.isset("target") ? cmdline.get_value("target") : top;
  emittert emitter(module.module_items(), sources.front());
  const contextt context{
    top, target, rtl, symbols, sources, model, module, emitter};

  json_objectt output;
  json_arrayt proposals;
  std::string prompt;
  const bool transform = cmdline.isset("transform");
  const auto name = cmdline.get_value(transform ? "transform" : "assume");
  if(transform)
  {
    auto result = run<transformationt>(name, context);
    prompt = result.pending_prompt;
    json_arrayt metadata;
    if(cmdline.isset("edit"))
    {
      edits_t combined;
      for(auto &index : cmdline.get_values("edit"))
      {
        const auto &edit = result.proposals.at(std::stoul(index));
        if(edit.items.empty())
          throw ebmc_errort{} << "Cannot compose opaque candidates";
        for(auto &item : edit.items)
          if(!combined.insert(item).second)
            throw ebmc_errort{} << "Conflicting module edits";
      }
      proposals.push_back(json_stringt(emitter.render(combined)));
    }
    else
      for(const auto &proposal : result.proposals)
      {
        proposals.push_back(json_stringt(
          proposal.items.empty() ? proposal.systemverilog
                                 : emitter.render(proposal.items)));
        json_objectt meta;
        meta["signal"] = json_stringt(proposal.signal);
        meta["width"] = json_numbert(std::to_string(proposal.width));
        auto &nodes = meta["items"].make_array();
        for(auto &item : proposal.items)
          nodes.push_back(json_numbert(std::to_string(item.first)));
        metadata.push_back(std::move(meta));
      }
    output["edits"] = std::move(metadata);
  }
  else
  {
    const auto candidate = read_file(cmdline.get_value("candidate"));
    const auto trace = cmdline.isset("trace")
                         ? read_file(cmdline.get_value("trace"))
                         : std::string{};
    auto result = run<assumptiont>(name, discoveryt{context, candidate, trace});
    prompt = result.pending_prompt;
    for(const auto &proposal : result.proposals)
      proposals.push_back(json_stringt(proposal.predicate));
  }
  output["kind"] = json_stringt(transform ? "systemverilog" : "predicate");
  output["module"] = json_stringt(name);
  output["top"] = json_stringt(context.top);
  output["target"] = json_stringt(context.target);
  output["status"] = json_stringt(prompt.empty() ? "unverified" : "pending");
  if(!prompt.empty())
    output["prompt"] = json_stringt(prompt);
  output["proposals"] = std::move(proposals);
  std::cout << output << '\n';
}
} // namespace vrs
