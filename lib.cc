#include "lib.h"

#include <cstdio>
#include <utility>
#include <string>
#include <string_view>
#include <vector>
#include <expected>
#include <optional>
#include <charconv>
#include <fmt/core.h>

using namespace std::literals::string_view_literals;

static constexpr auto WHITESPACE = " \t\r\n"sv;

static std::string_view trim(std::string_view s) {
  const auto start = s.find_first_not_of(WHITESPACE);
  if (start == std::string_view::npos) {
    return {};
  }
  const auto end = s.find_last_not_of(WHITESPACE);
  return s.substr(start, end - start + 1);
}

static std::optional<int> parse_int(std::string_view s) {
  int value = 0;
  auto res = std::from_chars(s.data(), s.data() + s.size(), value);
  if (res.ec == std::errc()) {
    return value;
  }
  return std::nullopt;
}

template <typename T> using Buffer = std::vector<T>;

struct Error {
  std::string message;
  int line;

  Error(int line, std::string_view msg) : message(msg), line(line) {}
};

template <typename T> using Result = std::expected<T, Error>;

using Name = std::string;

struct StringList {
  Buffer<Name> items;
};

struct Package {
  Name name;
  int version{0};
  int size{0};
  Buffer<Name> depends;
  Buffer<Name> features;
  bool has_version{false};
  bool has_size{false};

  Package(std::string name) : name(std::move(name)) {}
};



struct Task {
  Name name;
  Name uses_package;
  int cost{0};
  Buffer<Name> requires_tasks;
  bool has_uses{false};
  bool has_cost{false};

  Task(std::string name) : name(std::move(name)) {}
};

struct Config {
  Buffer<Package> packages;
  Buffer<Task> tasks;
};

static int find_package_index(const Config &cfg, std::string_view n) {
  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    if (cfg.packages[i].name == n)
      return i;
  }
  return -1;
}

static int find_task_index(const Config &cfg, std::string_view n) {
  for (std::size_t i = 0; i < cfg.tasks.size(); ++i) {
    if (cfg.tasks[i].name == n)
      return i;
  }
  return -1;
}

static Buffer<Name> split_words(std::string_view line) {
  Buffer<Name> out_words;
  while(true) {
    const auto start_pos = line.find_first_not_of(WHITESPACE);
    if (start_pos == std::string_view::npos) {
      return out_words;
    }
    const auto end_pos = line.find_first_of(WHITESPACE, start_pos);
    out_words.push_back(std::string(line.substr(start_pos, end_pos - start_pos)));
    if (end_pos == std::string_view::npos) {
      return out_words;
    }
    line = line.substr(end_pos);
  }
}

struct LineReader {
  std::string_view text;
  std::size_t pos{0};
  int line{1};

  LineReader(std::string_view text) : text(text) {}
};

struct ReadLineResult {
  std::string_view line;
  int line_no;

  ReadLineResult(std::string_view line, int line_no) : line(line), line_no(line_no) {}
};

static std::optional<ReadLineResult> line_reader_next(LineReader &r) {
  const auto pos_of_newline = r.text.find('\n', r.pos);
  if (pos_of_newline == std::string_view::npos) {
    if (r.pos >= r.text.size()) {
      return std::nullopt;
    }
    ReadLineResult res(r.text.substr(r.pos), r.line++);
    r.pos = r.text.size();
    return res;
  }
  ReadLineResult res(r.text.substr(r.pos, pos_of_newline - r.pos), r.line++);
  r.pos = pos_of_newline + 1;
  return res;
}

static bool is_comment_or_empty(std::string_view line) {
  const auto trimmed = trim(line);
  return trimmed.empty() || trimmed[0] == '#';
}

static Result<Config> parse_config(std::string_view text) {
  LineReader reader(text);
  Config out_cfg;

  enum ParseState { STATE_NONE, STATE_PACKAGE, STATE_TASK };

  ParseState state = STATE_NONE;
  int current_package = -1;
  int current_task = -1;

  while (true) {
    auto lr_opt = line_reader_next(reader);
    if (!lr_opt.has_value())
      break;

    const auto line = trim(lr_opt.value().line);
    const auto line_no = lr_opt.value().line_no;

    if (is_comment_or_empty(line)) {
      continue;
    }

    const auto words = split_words(line);
    if (words.empty())
      continue;

    if (words[0] == "package"sv) {
      if (words.size() != 2) {
        return std::unexpected(Error(line_no, "package requires exactly one name"sv));
      }
      if (find_package_index(out_cfg, words[1]) >= 0) {
        return std::unexpected(Error(line_no, "duplicate package"sv));
      }
      out_cfg.packages.push_back(Package(words[1]));
      current_package = out_cfg.packages.size() - 1;
      current_task = -1;
      state = STATE_PACKAGE;
      continue;
    }

    if (words[0] == "task"sv) {
      if (words.size() != 2) {
        return std::unexpected(Error(line_no, "task requires exactly one name"sv));
      }
      if (find_task_index(out_cfg, words[1]) >= 0) {
        return std::unexpected(Error(line_no, "duplicate task"sv));
      }
      Task t = Task(words[1]);
      out_cfg.tasks.push_back(std::move(t));
      current_task = out_cfg.tasks.size() - 1;
      current_package = -1;
      state = STATE_TASK;
      continue;
    }

    if (state == STATE_PACKAGE) {
      Package &p = out_cfg.packages[current_package];

      if (words[0] == "version"sv) {
        if (words.size() != 2) {
          return std::unexpected(Error(line_no, "version requires one integer"sv));
        }
        const auto v = parse_int(words[1]);
        if (!v) {
          return std::unexpected(Error(line_no, "invalid version integer"sv));
        }
        p.version = *v;
        p.has_version = true;
        continue;
      }

      if (words[0] == "size"sv) {
        if (words.size() != 2) {
          return std::unexpected(Error(line_no, "size requires one integer"sv));
        }
        const auto v = parse_int(words[1]);
        if (!v) {
          return std::unexpected(Error(line_no, "invalid size integer"sv));
        }
        p.size = *v;
        p.has_size = true;
        continue;
      }

      if (words[0] == "depends"sv) {
        if (words.size() < 2) {
          return std::unexpected(Error(line_no, "depends requires at least one package name"sv));
        }
        for (std::size_t i = 1; i < words.size(); ++i) {
          p.depends.push_back(words[i]);
        }
        continue;
      }

      if (words[0] == "feature"sv) {
        if (words.size() != 2) {
          return std::unexpected(Error(line_no, "feature requires one name"sv));
        }
        p.features.push_back(words[1]);
        continue;
      }

      return std::unexpected(Error(line_no, "unknown package directive"sv));
    }

    if (state == STATE_TASK) {
      Task &t = out_cfg.tasks[current_task];

      if (words[0] == "uses"sv) {
        if (words.size() != 2) {
          return std::unexpected(Error(line_no, "uses requires one package name"sv));
        }
        t.uses_package = words[1];
        t.has_uses = true;
        continue;
      }

      if (words[0] == "cost"sv) {
        if (words.size() != 2) {
          return std::unexpected(Error(line_no, "cost requires one integer"sv));
        }
        const auto v = parse_int(words[1]);
        if (!v) {
          return std::unexpected(Error(line_no, "invalid cost integer"sv));
        }
        t.cost = *v;
        t.has_cost = true;
        continue;
      }

      if (words[0] == "requires"sv) {
        if (words.size() < 2) {
          return std::unexpected(Error(line_no, "requires needs at least one task name"sv));
        }
        for (std::size_t i = 1; i < words.size(); ++i) {
          t.requires_tasks.push_back(words[i]);
        }
        continue;
      }

      return std::unexpected(Error(line_no, "unknown task directive"sv));
    }

    return std::unexpected(Error(line_no, "directive outside of package or task block"sv));
  }

  return out_cfg;
}

static Result<void> validate_config(const Config &cfg) {
  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    const Package &p = cfg.packages[i];
    if (!p.has_version) {
     return std::unexpected(Error(0, "package missing version"sv));
    }
    if (!p.has_size) {
      return std::unexpected(Error(0, "package missing size"sv));
    }

    for (std::size_t d = 0; d < p.depends.size(); ++d) {
      if (find_package_index(cfg, p.depends[d]) < 0) {
        return std::unexpected(Error(0, "package dependency refers to unknown package"sv));
      }
    }
  }

  for (std::size_t i = 0; i < cfg.tasks.size(); ++i) {
    const Task &t = cfg.tasks[i];
    if (!t.has_uses) {
      return std::unexpected(Error(0, "task missing uses"sv));
    }
    if (!t.has_cost) {
      return std::unexpected(Error(0, "task missing cost"sv));
    }
    if (find_package_index(cfg, t.uses_package) < 0) {
      return std::unexpected(Error(0, "task uses unknown package"sv));
    }
    for (std::size_t r = 0; r < t.requires_tasks.size(); ++r) {
      if (find_task_index(cfg, t.requires_tasks[r]) < 0) {
        return std::unexpected(Error(0, "task requires unknown task"sv));
      }
    }
  }

  return {};
}

struct IntStack {
  Buffer<int> items;
  void push(int v) { items.push_back(v); }
  bool empty() const { return items.empty(); }
  int pop() { 
    auto item = items.back();
    items.pop_back();
    return item;
  }
};

static Result<void> detect_package_cycle_dfs(const Config &cfg, int index, Buffer<int> &color) {
  color[index] = 1;
  const Package &p = cfg.packages[index];

  for (std::size_t i = 0; i < p.depends.size(); ++i) {
    int dep = find_package_index(cfg, p.depends[i]);
    if (dep < 0)
      continue;
    if (color[dep] == 1) {
     return std::unexpected(Error(0, "package cycle detected"sv));
    }
    if (color[dep] == 0) {
      const auto res = detect_package_cycle_dfs(cfg, dep, color);
      if (!res) {
        return std::unexpected(res.error());
      }
    }
  }

  color[index] = 2;
  return {};
}

static Result<void> detect_task_cycle_dfs(const Config &cfg, int index, Buffer<int> &color) {
  color[index] = 1;
  const Task &t = cfg.tasks[index];

  for (std::size_t i = 0; i < t.requires_tasks.size(); ++i) {
    int dep = find_task_index(cfg, t.requires_tasks[i]);
    if (dep < 0)
      continue;
    if (color[dep] == 1) {
      return std::unexpected(Error(0, "task cycle detected"sv));
    }
    if (color[dep] == 0) {
      const auto res = detect_task_cycle_dfs(cfg, dep, color);
      if (!res) {
        return std::unexpected(res.error());
      }
    }
  }

  color[index] = 2;
  return {};

}

static Result<void> detect_cycles(const Config &cfg) {
  Buffer<int> pcolor;
  pcolor.reserve(cfg.packages.size());
  for (std::size_t i = 0; i < cfg.packages.size(); ++i)
    pcolor.push_back(0);

  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    if (pcolor[i] == 0) {
      const auto res = detect_package_cycle_dfs(cfg, i, pcolor);
      if (!res) {
        return std::unexpected(res.error());
      }
    }
  }

  Buffer<int> tcolor;
  tcolor.reserve(cfg.tasks.size());
  for (std::size_t i = 0; i < cfg.tasks.size(); ++i)
    tcolor.push_back(0);

  for (std::size_t i = 0; i < cfg.tasks.size(); ++i) {
    if (tcolor[i] == 0) {
      const auto res = detect_task_cycle_dfs(cfg, i, tcolor);
      if (!res) {
        return std::unexpected(res.error());
      }
    }
  }

  return {};
}

static void topo_packages_dfs(const Config &cfg, int index,
                              Buffer<int> &visited, Buffer<int> &out_order) {
  visited[index] = 1;
  const Package &p = cfg.packages[index];
  for (std::size_t i = 0; i < p.depends.size(); ++i) {
    int dep = find_package_index(cfg, p.depends[i]);
    if (dep >= 0 && !visited[dep]) {
      topo_packages_dfs(cfg, dep, visited, out_order);
    }
  }
  out_order.push_back(index);
}

static Buffer<int> package_build_order(const Config &cfg) {
  Buffer<int> visited;
  visited.reserve(cfg.packages.size());
  for (std::size_t i = 0; i < cfg.packages.size(); ++i)
    visited.push_back(0);

  Buffer<int> order;
  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    if (!visited[i]) {
      topo_packages_dfs(cfg, i, visited, order);
    }
  }
  return order;
}

static int compute_transitive_size_dfs(const Config &cfg, int index,
                                       Buffer<int> &memo, Buffer<int> &busy) {
  if (memo[index] >= 0)
    return memo[index];
  if (busy[index])
    return 0;

  busy[index] = 1;
  int total = cfg.packages[index].size;
  for (std::size_t i = 0; i < cfg.packages[index].depends.size(); ++i) {
    int dep = find_package_index(cfg, cfg.packages[index].depends[i]);
    if (dep >= 0) {
      total += compute_transitive_size_dfs(cfg, dep, memo, busy);
    }
  }
  busy[index] = 0;
  memo[index] = total;
  return total;
}

struct PackageReport {
  Name name;
  int version;
  int direct_size;
  int transitive_size;
  int dependency_count;
  int feature_count;
};

static Buffer<PackageReport> make_package_reports(const Config &cfg) {
  Buffer<int> memo;
  memo.reserve(cfg.packages.size());
  for (std::size_t i = 0; i < cfg.packages.size(); ++i)
    memo.push_back(-1);

  Buffer<int> busy;
  busy.reserve(cfg.packages.size());
  for (std::size_t i = 0; i < cfg.packages.size(); ++i)
    busy.push_back(0);

  Buffer<PackageReport> reports;
  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    PackageReport r;
    r.name = cfg.packages[i].name;
    r.version = cfg.packages[i].version;
    r.direct_size = cfg.packages[i].size;
    r.transitive_size = compute_transitive_size_dfs(cfg, i, memo, busy);
    r.dependency_count = cfg.packages[i].depends.size();
    r.feature_count = cfg.packages[i].features.size();
    reports.push_back(std::move(r));
  }

  return reports;
}

struct TaskReport {
  Name name;
  Name package_name;
  int cost;
  int prerequisite_count;
  int package_transitive_size;
};

static int transitive_size_for_package(const Config &cfg, int pkg_index) {
  Buffer<int> memo;
  memo.reserve(cfg.packages.size());
  for (std::size_t i = 0; i < cfg.packages.size(); ++i)
    memo.push_back(-1);

  Buffer<int> busy;
  busy.reserve(cfg.packages.size());
  for (std::size_t i = 0; i < cfg.packages.size(); ++i)
    busy.push_back(0);

  return compute_transitive_size_dfs(cfg, pkg_index, memo, busy);
}

static Buffer<TaskReport> make_task_reports(const Config &cfg) {
  Buffer<TaskReport> reports;
  for (std::size_t i = 0; i < cfg.tasks.size(); ++i) {
    TaskReport r;
    r.name = cfg.tasks[i].name;
    r.package_name = cfg.tasks[i].uses_package;
    r.cost = cfg.tasks[i].cost;
    r.prerequisite_count = cfg.tasks[i].requires_tasks.size();
    int p = find_package_index(cfg, cfg.tasks[i].uses_package);
    r.package_transitive_size =
        p >= 0 ? transitive_size_for_package(cfg, p) : 0;
    reports.push_back(std::move(r));
  }
  return reports;
}

static void
sort_package_reports_by_transitive_size(Buffer<PackageReport> &reports) {
  for (std::size_t i = 0; i < reports.size(); ++i) {
    for (std::size_t j = i + 1; j < reports.size(); ++j) {
      if (reports[j].transitive_size > reports[i].transitive_size) {
        PackageReport tmp = reports[i];
        reports[i] = reports[j];
        reports[j] = tmp;
      }
    }
  }
}

static void sort_task_reports_by_cost(Buffer<TaskReport> &reports) {
  for (std::size_t i = 0; i < reports.size(); ++i) {
    for (std::size_t j = i + 1; j < reports.size(); ++j) {
      if (reports[j].cost > reports[i].cost) {
        TaskReport tmp = reports[i];
        reports[i] = reports[j];
        reports[j] = tmp;
      }
    }
  }
}

static int total_package_direct_size(const Config &cfg) {
  int total = 0;
  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    total += cfg.packages[i].size;
  }
  return total;
}

static int total_task_cost(const Config &cfg) {
  int total = 0;
  for (std::size_t i = 0; i < cfg.tasks.size(); ++i) {
    total += cfg.tasks[i].cost;
  }
  return total;
}

static int find_heaviest_package_index(const Buffer<PackageReport> &reports) {
  if (reports.empty())
    return -1;

  int best = 0;
  for (std::size_t i = 1; i < reports.size(); ++i) {
    if (reports[i].transitive_size > reports[best].transitive_size) {
      best = i;
    }
  }

  return best;
}

enum QueryKind { QUERY_NONE, QUERY_PACKAGE, QUERY_TASK };

struct QueryResult {
  QueryKind kind;
  int index;
};

static QueryResult query_entity_by_name(const Config &cfg, std::string_view name) {
  QueryResult q;
  q.kind = QUERY_NONE;
  q.index = -1;

  int p = find_package_index(cfg, name);
  if (p >= 0) {
    q.kind = QUERY_PACKAGE;
    q.index = p;
    return q;
  }

  int t = find_task_index(cfg, name);
  if (t >= 0) {
    q.kind = QUERY_TASK;
    q.index = t;
    return q;
  }

  return q;
}

static void print_line(FILE *out) {
  fmt::print(
      out, "------------------------------------------------------------\n"sv);
}

static void print_package(FILE *out, const Package &p) {
  fmt::print(out, "package {}\n"sv, p.name);
  fmt::print(out, "  version: {}\n"sv, p.version);
  fmt::print(out, "  size: {}\n"sv, p.size);

  fmt::print(out, "  depends:"sv);
  if (p.depends.empty()) {
    fmt::print(out, " <none>"sv);
  } else {
    for (std::size_t i = 0; i < p.depends.size(); ++i) {
      fmt::print(out, " {}"sv, p.depends[i]);
    }
  }
  fmt::print(out, "\n"sv);

  fmt::print(out, "  features:"sv);
  if (p.features.empty()) {
    fmt::print(out, " <none>"sv);
  } else {
    for (std::size_t i = 0; i < p.features.size(); ++i) {
      fmt::print(out, " {}"sv, p.features[i]);
    }
  }
  fmt::print(out, "\n"sv);
}

static void print_task(FILE *out, const Task &t) {
  fmt::print(out, "task {}\n"sv, t.name);
  fmt::print(out, "  uses: {}\n"sv, t.uses_package);
  fmt::print(out, "  cost: {}\n"sv, t.cost);

  fmt::print(out, "  requires:"sv);
  if (t.requires_tasks.empty()) {
    fmt::print(out, " <none>"sv);
  } else {
    for (std::size_t i = 0; i < t.requires_tasks.size(); ++i) {
      fmt::print(out, " {}"sv, t.requires_tasks[i]);
    }
  }
  fmt::print(out, "\n"sv);
}

static void print_build_order(FILE *out, const Config &cfg,
                              const Buffer<int> &order) {
  fmt::print(out, "package build order:\n"sv);
  for (std::size_t i = 0; i < order.size(); ++i) {
    fmt::print(out, "  {}. {}\n"sv, i + 1, cfg.packages[order[i]].name);
  }
}

static void print_package_reports(FILE *out,
                                  const Buffer<PackageReport> &reports) {
  fmt::print(out, "package reports (by transitive size desc):\n"sv);
  for (std::size_t i = 0; i < reports.size(); ++i) {
    const PackageReport &r = reports[i];
    fmt::print(
        out, "  {:<10} version={} direct={} transitive={} deps={} features={}\n"sv,
        r.name, r.version, r.direct_size, r.transitive_size,
        r.dependency_count, r.feature_count);
  }
}

static void print_task_reports(FILE *out, const Buffer<TaskReport> &reports) {
  fmt::print(out, "task reports (by cost desc):\n"sv);
  for (std::size_t i = 0; i < reports.size(); ++i) {
    const TaskReport &r = reports[i];
    fmt::print(out,
                 "  {:<10} uses={:<10} cost={} prereqs={} pkg-transitive={}\n"sv,
                 r.name, r.package_name, r.cost, r.prerequisite_count,
                 r.package_transitive_size);
  }
}

static void print_summary(FILE *out, const Config &cfg,
                          const Buffer<PackageReport> &package_reports) {
  fmt::print(out, "summary:\n"sv);
  fmt::print(out, "  package count: {}\n"sv, cfg.packages.size());
  fmt::print(out, "  task count: {}\n"sv, cfg.tasks.size());
  fmt::print(out, "  total package direct size: {}\n"sv,
               total_package_direct_size(cfg));
  fmt::print(out, "  total task cost: {}\n"sv, total_task_cost(cfg));

  int heavy = find_heaviest_package_index(package_reports);
  if (heavy >= 0) {
    const PackageReport &r = package_reports[heavy];
    fmt::print(out, "  heaviest package: {} ({})\n"sv, r.name,
                 r.transitive_size);
  } else {
    fmt::print(out, "  heaviest package: <none>\n"sv);
  }
}

static void print_query(FILE *out, const Config &cfg, std::string_view name) {
  QueryResult q = query_entity_by_name(cfg, name);
  if (q.kind == QUERY_NONE) {
    fmt::print(out, "query '{}': not found\n"sv, name);
    return;
  }

  if (q.kind == QUERY_PACKAGE) {
    fmt::print(out, "query '{}': found package\n"sv, name);
    print_package(out, cfg.packages[q.index]);
    return;
  }

  if (q.kind == QUERY_TASK) {
    fmt::print(out, "query '{}': found task\n"sv, name);
    print_task(out, cfg.tasks[q.index]);
    return;
  }
}

int run(const char* config, FILE *out) {
  const auto cfg_res = parse_config(config);
  if (!cfg_res) {
    fmt::print(out, "parse error at line {}: {}\n"sv, cfg_res.error().line, cfg_res.error().message);
    return 1;
  }
  const Config &cfg = cfg_res.value();

  if (const auto res = validate_config(cfg); !res) {
    fmt::print(out, "validation error: {}\n"sv, res.error().message);
    return 1;
  }

  if (const auto res = detect_cycles(cfg); !res) {
    fmt::print(out, "cycle error: {}\n"sv, res.error().message);
    return 1;
  }

  print_line(out);
  fmt::print(out, "raw config objects\n"sv);
  print_line(out);

  for (std::size_t i = 0; i < cfg.packages.size(); ++i) {
    print_package(out, cfg.packages[i]);
  }
  for (std::size_t i = 0; i < cfg.tasks.size(); ++i) {
    print_task(out, cfg.tasks[i]);
  }

  print_line(out);
  Buffer<int> order = package_build_order(cfg);
  print_build_order(out, cfg, order);

  print_line(out);
  Buffer<PackageReport> package_reports = make_package_reports(cfg);
  sort_package_reports_by_transitive_size(package_reports);
  print_package_reports(out, package_reports);

  print_line(out);
  Buffer<TaskReport> task_reports = make_task_reports(cfg);
  sort_task_reports_by_cost(task_reports);
  print_task_reports(out, task_reports);

  print_line(out);
  print_summary(out, cfg, package_reports);

  print_line(out);
  print_query(out, cfg, "app"sv);
  print_line(out);
  print_query(out, cfg, "package"sv);
  print_line(out);
  print_query(out, cfg, "missing"sv);
  print_line(out);

  return 0;
}
