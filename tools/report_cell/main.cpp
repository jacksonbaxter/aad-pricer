// Reads one cell of a report file with the results area's own readers (results/results_file.hpp,
// results/report.hpp), so that a summary written elsewhere, such as by scripts/report_summary.py,
// is shown to be readable as the pages' tool reads a report: by section, row and column.
//
//   aadp_report_cell <file> <section> <row> <column>   prints the cell as written
//   aadp_report_cell <file>                            prints how the file reads
//
// The second form prints the number of report tables and whether the file passes as a stamped
// run (validate_stamped); a summary must not. Exit 0 when the file reads as a report and the cell,
// if asked for, exists; 1 otherwise, with the reason on stderr; 2 on bad usage.
#include <exception>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#include "results/report.hpp"
#include "results/results_file.hpp"

namespace {

constexpr int kExitRefused = 1;
constexpr int kExitUsage = 2;

int Refuse(const std::string& why) {
  std::cerr << "aadp_report_cell: " << why << "\n";
  return kExitRefused;
}

}  // namespace

// NOLINTNEXTLINE(misc-const-correctness): the standard fixes the signature of main.
int main(int argc, char** argv) try {
  if (argc != 2 && argc != 5) {
    std::cerr << "usage: aadp_report_cell <file> [<section> <row> <column>]\n";
    return kExitUsage;
  }
  const std::ifstream in(argv[1], std::ios::binary);
  if (!in) return Refuse("cannot read the file");
  std::ostringstream text;
  text << in.rdbuf();
  const auto file = aadp::results::parse_results_file(text.str());
  if (!file) return Refuse(file.error());
  const auto tables = aadp::results::read_report(*file);
  if (!tables) return Refuse(tables.error().detail);
  if (argc == 2) {
    const auto stamped = aadp::results::validate_stamped(*file);
    std::cout << "report tables: " << tables->size() << "; as a stamped run: "
              << (stamped ? std::string("accepted") : "refused (" + stamped.error() + ")") << "\n";
    return 0;
  }
  const std::string_view section = argv[2];
  for (const aadp::results::ReportTable& table : *tables) {
    if (std::string(aadp::results::kReportPrefix) + table.name != section) continue;
    const aadp::results::ReportRow* row = table.row(argv[3]);
    const auto column = table.column(argv[4]);
    if (row == nullptr || !column) {
      return Refuse("no such row or column in " + std::string(section));
    }
    std::cout << row->cells[*column] << "\n";
    return 0;
  }
  return Refuse("no section " + std::string(section));
} catch (const std::exception& error) {
  std::cerr << "aadp_report_cell: " << error.what() << "\n";
  return kExitRefused;
}
