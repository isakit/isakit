package main

import (
	"encoding/json"
	"encoding/xml"
	"flag"
	"fmt"
	"io"
	"log"
	"os"
	"path/filepath"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"sync"
)

func main() {
	log.SetFlags(0)

	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "Usage: asl-extract [flags] <isa-xml-dir> <output-dir>\n\n")
		fmt.Fprintf(os.Stderr, "Extracts ASL1 pseudocode from Arm ISA XML spec files.\n\n")
		fmt.Fprintf(os.Stderr, "Flags:\n")
		flag.PrintDefaults()
	}

	jobs := flag.Int("j", 8, "number of parallel workers")
	sysregDir := flag.String("sysreg", "", "path to SysReg XML directory")
	featuresJSON := flag.String("features", "", "path to Features.json file")
	flag.Parse()

	if flag.NArg() != 2 {
		flag.Usage()
		os.Exit(1)
	}

	isaDir := flag.Arg(0)
	outDir := flag.Arg(1)

	if err := os.MkdirAll(outDir, 0o755); err != nil {
		log.Fatal(err)
	}

	// Extract shared pseudocode.
	sharedPath := filepath.Join(isaDir, "shared_pseudocode.xml")
	if err := extractSharedPseudocode(sharedPath, outDir); err != nil {
		log.Fatalf("shared pseudocode: %v", err)
	}

	// Generate PMU event type stubs from shared pseudocode,
	// matching herdtools7 Makefile pmu_event_types.asl target.
	if err := generatePMUEventTypes(outDir); err != nil {
		log.Fatalf("pmu event types: %v", err)
	}

	// Extract instruction semantics.
	xmlFiles, err := filepath.Glob(filepath.Join(isaDir, "*.xml"))
	if err != nil {
		log.Fatal(err)
	}

	var instrFiles []string
	for _, f := range xmlFiles {
		if filepath.Base(f) == "shared_pseudocode.xml" {
			continue
		}
		instrFiles = append(instrFiles, f)
	}

	if err := extractInstructions(instrFiles, outDir, *jobs); err != nil {
		log.Fatalf("instructions: %v", err)
	}

	// Build encoding name -> function name map and extract decode tree.
	encMap, err := buildEncNameMap(instrFiles, *jobs)
	if err != nil {
		log.Fatalf("encoding map: %v", err)
	}
	encIndexPath := filepath.Join(isaDir, "encodingindex.xml")
	if err := extractDecodeTree(encIndexPath, outDir, encMap); err != nil {
		log.Fatalf("decode tree: %v", err)
	}

	// Extract system registers if provided.
	// Only extract registers referenced by the shared pseudocode and instructions.
	if *sysregDir != "" {
		usedRegs, err := findUsedRegisters(outDir)
		if err != nil {
			log.Fatalf("finding used registers: %v", err)
		}
		if err := extractSysRegs(*sysregDir, outDir, *jobs, usedRegs); err != nil {
			log.Fatalf("sysregs: %v", err)
		}
	}

	// Extract features if provided.
	if *featuresJSON != "" {
		if err := extractFeatures(*featuresJSON, outDir); err != nil {
			log.Fatalf("features: %v", err)
		}
	}
}

// extractSharedPseudocode extracts all pseudocode sections from
// shared_pseudocode.xml into a single shared_pseudocode.asl file.
func extractSharedPseudocode(xmlPath, outDir string) error {
	f, err := os.Open(xmlPath)
	if err != nil {
		return err
	}
	defer f.Close()

	sections, err := parsePseudocodeSections(f)
	if err != nil {
		return fmt.Errorf("parsing %s: %w", xmlPath, err)
	}

	outPath := filepath.Join(outDir, "shared_pseudocode.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	for _, s := range sections {
		fmt.Fprintf(out, "%s\n\n", s.Text)
	}

	log.Printf("extracted %d shared pseudocode sections -> %s", len(sections), outPath)
	return nil
}

// generatePMUEventTypes greps PMU_\w+ identifiers from shared_pseudocode.asl
// and emits stub constant declarations, matching herdtools7 Makefile.
func generatePMUEventTypes(outDir string) error {
	sharedPath := filepath.Join(outDir, "shared_pseudocode.asl")
	data, err := os.ReadFile(sharedPath)
	if err != nil {
		return err
	}

	re := regexp.MustCompile(`\bPMU_\w+`)
	matches := re.FindAllString(string(data), -1)

	seen := make(map[string]bool)
	var names []string
	for _, m := range matches {
		if !seen[m] {
			seen[m] = true
			names = append(names, m)
		}
	}
	sort.Strings(names)

	outPath := filepath.Join(outDir, "pmu_event_types.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	for _, name := range names {
		fmt.Fprintf(out, "constant %s = Zeros{16};\n", name)
	}

	log.Printf("extracted %d PMU event constants -> %s", len(names), outPath)
	return nil
}

// extractInstructions extracts decode+execute pseudocode from each instruction
// XML file. Each instruction becomes a file under outDir/instructions/.
func extractInstructions(files []string, outDir string, jobs int) error {
	instrDir := filepath.Join(outDir, "instructions")
	if err := os.MkdirAll(instrDir, 0o755); err != nil {
		return err
	}

	sem := make(chan struct{}, jobs)
	var wg sync.WaitGroup
	var mu sync.Mutex
	var extracted, skipped int

	for _, xmlFile := range files {
		wg.Add(1)
		go func(path string) {
			defer wg.Done()
			sem <- struct{}{}
			defer func() { <-sem }()

			n, err := extractOneInstruction(path, instrDir)

			mu.Lock()
			defer mu.Unlock()
			if err != nil {
				log.Printf("warning: %s: %v", filepath.Base(path), err)
				skipped++
			} else if n == 0 {
				skipped++
			} else {
				extracted++
			}
		}(xmlFile)
	}

	wg.Wait()
	log.Printf("extracted %d instructions, skipped %d -> %s", extracted, skipped, instrDir)
	return nil
}

// extractOneInstruction processes a single instruction XML file and writes
// its ASL pseudocode. Returns the number of bytes written (0 if skipped).
func extractOneInstruction(xmlPath, instrDir string) (int, error) {
	f, err := os.Open(xmlPath)
	if err != nil {
		return 0, err
	}
	defer f.Close()

	instr, err := parseInstruction(f)
	if err != nil {
		return 0, err
	}
	if instr == nil {
		return 0, nil // alias or non-instruction, skip
	}

	outPath := filepath.Join(instrDir, instr.ID+".asl")
	out, err := os.Create(outPath)
	if err != nil {
		return 0, err
	}
	defer out.Close()

	var sb strings.Builder
	fmt.Fprintf(&sb, "// %s\n\n", instr.Title)

	for _, enc := range instr.Encodings {
		funcName := "instr_" + enc.Name
		fmt.Fprintf(&sb, "func %s (instruction: bits(32))\nbegin\n", funcName)

		// Bit unpacking from regdiagram (matches bundler.py asl_for_instruction_fields)
		fieldPositions := instrFieldPositions(enc.Fields)
		for _, fp := range fieldPositions {
			fmt.Fprintf(&sb, "    let %s = instruction[%s];\n", fp.name, fp.pos)
		}

		if len(fieldPositions) > 0 {
			sb.WriteString("\n")
		}

		// Decode
		if enc.Decode != "" {
			writeIndented(&sb, enc.Decode)
			sb.WriteString("\n")
		}

		// Postdecode
		if instr.PostDecode != "" {
			writeIndented(&sb, instr.PostDecode)
			sb.WriteString("\n")
		}

		// Execute
		if instr.Execute != "" {
			writeIndented(&sb, instr.Execute)
			sb.WriteString("\n")
		}

		sb.WriteString("end;\n\n")
	}

	n, err := out.WriteString(sb.String())
	return n, err
}

// extractSysRegs extracts system register type definitions from SysReg XML files.
// findUsedRegisters scans the extracted shared pseudocode and instruction files
// for accessor-style calls (UPPERCASE_NAME followed by '(' or '{') and returns
// the set of names. Only registers in this set will be extracted.
func findUsedRegisters(outDir string) (map[string]bool, error) {
	re := regexp.MustCompile(`\b([A-Z][A-Za-z0-9_]+)\s*[\(\{]`)
	used := make(map[string]bool)

	// Scan shared pseudocode.
	data, err := os.ReadFile(filepath.Join(outDir, "shared_pseudocode.asl"))
	if err != nil {
		return nil, err
	}
	for _, m := range re.FindAllSubmatch(data, -1) {
		used[string(m[1])] = true
	}

	// Scan instruction files.
	instrFiles, _ := filepath.Glob(filepath.Join(outDir, "instructions", "*.asl"))
	for _, f := range instrFiles {
		data, err := os.ReadFile(f)
		if err != nil {
			continue
		}
		for _, m := range re.FindAllSubmatch(data, -1) {
			used[string(m[1])] = true
		}
	}

	// Also include _Type references (for registers used as types).
	reType := regexp.MustCompile(`\b([A-Z][A-Z0-9_]+)_Type\b`)
	data, _ = os.ReadFile(filepath.Join(outDir, "shared_pseudocode.asl"))
	for _, m := range reType.FindAllSubmatch(data, -1) {
		used[string(m[1])] = true
	}

	return used, nil
}

func extractSysRegs(sysregDir, outDir string, jobs int, usedRegs map[string]bool) error {
	xmlFiles, err := filepath.Glob(filepath.Join(sysregDir, "*.xml"))
	if err != nil {
		return err
	}

	type regResult struct {
		path string
		regs []Register
		err  error
	}

	results := make(chan regResult, len(xmlFiles))
	sem := make(chan struct{}, jobs)
	var wg sync.WaitGroup

	for _, xmlFile := range xmlFiles {
		wg.Add(1)
		go func(path string) {
			defer wg.Done()
			sem <- struct{}{}
			defer func() { <-sem }()

			f, err := os.Open(path)
			if err != nil {
				results <- regResult{path: path, err: err}
				return
			}
			defer f.Close()

			regs, err := parseRegisterFile(f)
			results <- regResult{path: path, regs: regs, err: err}
		}(xmlFile)
	}

	go func() {
		wg.Wait()
		close(results)
	}()

	var allRegs []Register
	var extracted, skipped int
	seen := make(map[string]bool)

	for res := range results {
		if res.err != nil {
			log.Printf("warning: sysreg %s: %v", filepath.Base(res.path), res.err)
			skipped++
			continue
		}
		for _, reg := range res.regs {
			// Skip implementation-defined registers (matches bundler.py)
			if strings.HasPrefix(reg.LongName, "IMPLEMENTATION DEFINED") {
				continue
			}
			// Skip registers that need hand-written definitions.
			// Matches herdtools7 Makefile IGNORE_REGS.
			if ignoredRegs[reg.Name] {
				continue
			}
			if seen[reg.Name] {
				continue
			}
			// Only extract registers referenced by the spec.
			regBase := sanitizeName(reg.Name)
			needed := usedRegs[regBase]
			if !needed {
				for _, bn := range reg.BankedNames {
					if usedRegs[bn] {
						needed = true
						break
					}
				}
			}
			if !needed {
				skipped++
				continue
			}
			seen[reg.Name] = true
			allRegs = append(allRegs, reg)
			extracted++
		}
	}

	// Sort for deterministic output.
	sort.Slice(allRegs, func(i, j int) bool {
		return allRegs[i].Name < allRegs[j].Name
	})

	outPath := filepath.Join(outDir, "sysregs.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	// Registers whose shared_pseudocode.asl declares its own storage.
	// Matches herdtools7 Makefile DO_NOT_GENERATE_VARIABLES_FOR.
	noVarsFor := map[string]bool{
		"BRBTGT<n>_EL1": true,
		"BRBSRC<n>_EL1": true,
		"BRBINF<n>_EL1": true,
		"SVCR":          true,
	}

	for _, reg := range allRegs {
		fmt.Fprintf(out, "// %s (%s)\n", reg.LongName, reg.Name)
		fmt.Fprintf(out, "%s\n", reg.TypeDecl())
		if !noVarsFor[reg.Name] {
			fmt.Fprintf(out, "%s\n", reg.VarDecl())
			fmt.Fprintf(out, "%s\n\n", reg.AccessorDecl())
		} else {
			fmt.Fprint(out, "\n")
		}
	}

	log.Printf("extracted %d system registers, skipped %d -> %s", extracted, skipped, outPath)
	return nil
}

// extractFeatures generates a Feature enumeration type from Arm's Features.json.
// Matches herdtools7 build_features.py.
func extractFeatures(jsonPath, outDir string) error {
	data, err := os.ReadFile(jsonPath)
	if err != nil {
		return err
	}

	var obj struct {
		Parameters []struct {
			Name string `json:"name"`
		} `json:"parameters"`
	}
	if err := json.Unmarshal(data, &obj); err != nil {
		return fmt.Errorf("parsing %s: %w", jsonPath, err)
	}

	var names []string
	for _, p := range obj.Parameters {
		if strings.HasPrefix(p.Name, "FEAT") {
			names = append(names, p.Name)
		}
	}
	sort.Strings(names)

	outPath := filepath.Join(outDir, "features.asl")
	out, err := os.Create(outPath)
	if err != nil {
		return err
	}
	defer out.Close()

	fmt.Fprintf(out, "type Feature of enumeration {\n")
	for _, name := range names {
		fmt.Fprintf(out, "  %s,\n", name)
	}
	fmt.Fprintf(out, "};\n")

	log.Printf("extracted %d features -> %s", len(names), outPath)
	return nil
}

// Register holds an extracted system register definition.
type Register struct {
	Name      string
	LongName  string
	Length    int
	Fieldsets [][]RegField // one entry per <fields> element
	// For array registers (e.g. PMEVTYPER<n>_EL0):
	ArrayVar string // variable name, e.g. "n"
	ArrayMin int
	ArrayMax int
	// For banked registers (e.g. TTBCR with TTBCR_S and TTBCR_NS):
	BankedNames []string // e.g. ["TTBCR_S", "TTBCR_NS"]
}

// IsArray returns true if this register is a parameterized array.
func (r Register) IsArray() bool {
	return r.ArrayVar != ""
}

// RegField holds one bitfield of a system register.
type RegField struct {
	Name string
	MSB  int
	LSB  int
}

// mergedField is a field after merging slices with the same base name.
// Matches herdtools7 bundler.py merge_fields_with_slices.
type mergedField struct {
	name   string
	ranges []string // e.g. ["15:10", "9:0"]
}

// mergeFields groups fields by base name (stripping optional [slice] suffix)
// and merges their ranges, matching herdtools7 bundler.py.
//
// Within a fieldset, if the same full field name (including slice) appears
// multiple times with different ranges, the field is dropped entirely
// (matches bundler.py built_field_join default case). Fields with the same
// base name but different slices are then merged into a single field with
// comma-separated ranges (matches bundler.py merge_fields_with_slices /
// built_field_unions).
func mergeFields(fields []RegField) []mergedField {
	// Phase 1: Deduplicate full field names. If the same full name appears
	// with different ranges, drop it (matches built_field_join default).
	type rawField struct {
		fullName string
		baseName string
		rangeStr string
	}
	seen := make(map[string]string) // fullName -> range (first seen)
	dropped := make(map[string]bool)
	var valid []rawField
	for _, f := range fields {
		baseName := f.Name
		if idx := strings.IndexByte(baseName, '['); idx >= 0 {
			baseName = baseName[:idx]
		}
		if !validFieldName.MatchString(baseName) {
			continue
		}
		r := fmt.Sprintf("%d", f.MSB)
		if f.MSB != f.LSB {
			r = fmt.Sprintf("%d:%d", f.MSB, f.LSB)
		}
		if prev, ok := seen[f.Name]; ok {
			if prev != r {
				dropped[f.Name] = true
			}
			continue
		}
		seen[f.Name] = r
		valid = append(valid, rawField{fullName: f.Name, baseName: baseName, rangeStr: r})
	}

	// Phase 2: Group by base name and merge ranges (slice merging).
	type entry struct {
		field mergedField
		order int
	}
	byName := make(map[string]*entry)
	var order int
	for _, rf := range valid {
		if dropped[rf.fullName] {
			continue
		}
		if e, ok := byName[rf.baseName]; ok {
			// Deduplicate identical ranges.
			dup := false
			for _, existing := range e.field.ranges {
				if existing == rf.rangeStr {
					dup = true
					break
				}
			}
			if !dup {
				e.field.ranges = append(e.field.ranges, rf.rangeStr)
			}
		} else {
			byName[rf.baseName] = &entry{
				field: mergedField{name: rf.baseName, ranges: []string{rf.rangeStr}},
				order: order,
			}
			order++
		}
	}

	// Collect in first-seen order.
	sorted := make([]*entry, 0, len(byName))
	for _, e := range byName {
		sorted = append(sorted, e)
	}
	sort.Slice(sorted, func(i, j int) bool {
		return sorted[i].order < sorted[j].order
	})
	result := make([]mergedField, 0, len(sorted))
	for _, e := range sorted {
		result = append(result, e.field)
	}
	return result
}

// intersectFieldsets intersects multiple merged fieldsets, keeping only fields
// present in all fieldsets with the same range. Matches herdtools7 bundler.py
// built_field_join_dicts default case.
func intersectFieldsets(fieldsets [][]mergedField) []mergedField {
	if len(fieldsets) == 0 {
		return nil
	}
	if len(fieldsets) == 1 {
		return fieldsets[0]
	}
	// Build map from name -> range string for each fieldset.
	type fieldInfo struct {
		rangeStr string
		field    mergedField
	}
	maps := make([]map[string]fieldInfo, len(fieldsets))
	for i, fs := range fieldsets {
		m := make(map[string]fieldInfo)
		for _, f := range fs {
			m[f.name] = fieldInfo{rangeStr: strings.Join(f.ranges, ", "), field: f}
		}
		maps[i] = m
	}
	// Keep fields from the first fieldset that appear in all others with the same range.
	var result []mergedField
	for _, f := range fieldsets[0] {
		rangeStr := strings.Join(f.ranges, ", ")
		inAll := true
		for _, m := range maps[1:] {
			if info, ok := m[f.name]; !ok || info.rangeStr != rangeStr {
				inAll = false
				break
			}
		}
		if inAll {
			result = append(result, f)
		}
	}
	return result
}

// Registers to skip entirely because they need hand-written definitions.
// Matches herdtools7 Makefile IGNORE_REGS.
var ignoredRegs = map[string]bool{
	"ERRGSR<m>":    true,
	"CNTVOFF<n>":   true,
	"TRBMPAM_EL1":  true,
}

// Registers with conditional fieldsets where the bundler uses a rough union
// instead of strict intersection. Matches herdtools7 Makefile
// ALLOW_CONDITIONAL_FIELDS_FOR and ALLOW_MOVING_FIELDS_FOR.
var allowFieldUnionFor = map[string]bool{
	"CONTEXTIDR": true, "EDVIDSR": true,
	"MPAM0_EL1": true, "MPAM1_EL1": true, "MPAM2_EL2": true,
	"MPAM3_EL3": true, "MPAMHCR_EL2": true, "MPAMSM_EL1": true,
	"PAR_EL1": true, "PMCNTENSET_EL0": true, "PMINTENSET_EL1": true,
	"PMCR_EL0": true, "TCR2_EL2": true, "TCR2MASK_EL2": true,
	"TTBCR": true, "TTBR0": true, "TTBR0_EL1": true, "TTBR0_EL2": true,
	"TTBR0_EL3": true, "TTBR1": true, "TTBR1_EL1": true, "TTBR1_EL2": true,
	"VSESR_EL2": true, "VSTTBR_EL2": true, "VTTBR_EL2": true,
	// ALLOW_MOVING_FIELDS_FOR:
	"CPTR_EL2": true, "CPTRMASK_EL2": true, "TCR_EL2": true, "TCRMASK_EL2": true,
	// ALLOW_INCLUDED_FIELDS_FOR:
	"PAR": true, "RGSR_EL1": true, "TRBDEVID1": true, "MPAMIDR_EL1": true,
	// Additional registers with conditional fields not in herdtools7 lists:
	"TRCITEEDCR": true, "PMSFCR_EL1": true,
}

// unionFieldsets merges multiple fieldsets by taking a union: keep all fields
// from all fieldsets. When the same name appears with different ranges, keep
// the widest. Matches herdtools7 bundler.py ALLOW_CONDITIONAL_FIELDS_FOR /
// ALLOW_INCLUDED_FIELDS_FOR behavior.
func unionFieldsets(fieldsets [][]mergedField) []mergedField {
	type entry struct {
		field mergedField
		order int
		width int // total bit width
	}
	byName := make(map[string]*entry)
	var order int
	for _, fs := range fieldsets {
		for _, f := range fs {
			w := rangeWidth(f.ranges)
			if e, ok := byName[f.name]; ok {
				// Keep the widest version.
				if w > e.width {
					e.field = f
					e.width = w
				}
			} else {
				byName[f.name] = &entry{field: f, order: order, width: w}
				order++
			}
		}
	}
	sorted := make([]*entry, 0, len(byName))
	for _, e := range byName {
		sorted = append(sorted, e)
	}
	sort.Slice(sorted, func(i, j int) bool {
		return sorted[i].order < sorted[j].order
	})
	result := make([]mergedField, 0, len(sorted))
	for _, e := range sorted {
		result = append(result, e.field)
	}
	return result
}

// rangeWidth computes total bit width from range strings like ["15:10", "9:0"].
func rangeWidth(ranges []string) int {
	total := 0
	for _, r := range ranges {
		parts := strings.SplitN(r, ":", 2)
		if len(parts) == 2 {
			var msb, lsb int
			fmt.Sscanf(parts[0], "%d", &msb)
			fmt.Sscanf(parts[1], "%d", &lsb)
			total += msb - lsb + 1
		} else {
			total += 1
		}
	}
	return total
}

// TypeDecl returns the ASL type declaration for this register.
func (r Register) TypeDecl() string {
	typeName := sanitizeName(r.Name) + "_Type"
	if len(r.Fieldsets) == 0 {
		return fmt.Sprintf("type %s of bits(%d);", typeName, r.Length)
	}

	// Merge each fieldset independently (handles slice merging within a fieldset),
	// then combine across fieldsets. Matches herdtools7 bundler.py build_fieldset.
	mergedSets := make([][]mergedField, len(r.Fieldsets))
	for i, fs := range r.Fieldsets {
		mergedSets[i] = mergeFields(fs)
	}
	var fields []mergedField
	if allowFieldUnionFor[sanitizeName(r.Name)] {
		fields = unionFieldsets(mergedSets)
	} else {
		fields = intersectFieldsets(mergedSets)
	}

	if len(fields) == 0 {
		return fmt.Sprintf("type %s of bits(%d);", typeName, r.Length)
	}

	var sb strings.Builder
	fmt.Fprintf(&sb, "type %s of bits(%d) {\n", typeName, r.Length)
	for _, f := range fields {
		fmt.Fprintf(&sb, "  [%s] %s,\n", strings.Join(f.ranges, ", "), f.name)
	}
	sb.WriteString("};")
	return sb.String()
}

// arrayName replaces <var> in the register name with the given index,
// matching herdtools7 bundler.py generate_array_accessors.
// e.g. arrayName("PMEVTYPER<n>_EL0", "n", 5) => "PMEVTYPER5_EL0"
// Falls back to replacing the first <...> if the variable name doesn't match.
func arrayName(name, varName string, idx int) string {
	target := fmt.Sprintf("<%s>", varName)
	if strings.Contains(name, target) {
		return strings.Replace(name, target, fmt.Sprintf("%d", idx), 1)
	}
	// Fallback: replace first <...> (handles XML metadata mismatches).
	start := strings.IndexByte(name, '<')
	if start >= 0 {
		if end := strings.IndexByte(name[start:], '>'); end >= 0 {
			return fmt.Sprintf("%s%d%s", name[:start], idx, name[start+end+1:])
		}
	}
	return fmt.Sprintf("%s%d", name, idx)
}

// VarDecl returns the ASL variable declaration(s) for this register.
// accessorNames returns all accessor/variable names for this register.
// For banked registers, includes the base name plus banked variants.
// Matches herdtools7 bundler.py build_global_variable_declarations.
func (r Register) accessorNames() []string {
	base := sanitizeName(r.Name)
	names := []string{base}
	names = append(names, r.BankedNames...)
	return names
}

func (r Register) VarDecl() string {
	typeName := sanitizeName(r.Name) + "_Type"
	if r.IsArray() {
		// Array register: emit one variable per index.
		var sb strings.Builder
		for i := r.ArrayMin; i <= r.ArrayMax; i++ {
			fmt.Fprintf(&sb, "var _%s: %s;\n", arrayName(r.Name, r.ArrayVar, i), typeName)
		}
		return strings.TrimRight(sb.String(), "\n")
	}
	// Simple or banked register.
	var sb strings.Builder
	for _, name := range r.accessorNames() {
		fmt.Fprintf(&sb, "var _%s: %s;\n", name, typeName)
	}
	return strings.TrimRight(sb.String(), "\n")
}

// AccessorDecl returns the ASL accessor declaration for this register.
func (r Register) AccessorDecl() string {
	typeName := sanitizeName(r.Name) + "_Type"
	if !r.IsArray() {
		// Simple or banked register: one accessor per name.
		var sb strings.Builder
		for i, name := range r.accessorNames() {
			if i > 0 {
				sb.WriteString("\n")
			}
			fmt.Fprintf(&sb, `accessor %s() <=> v: %s
begin
  readonly getter
    return _%s;
  end;

  setter
    _%s = v;
  end;
end;`, name, typeName, name, name)
		}
		return sb.String()
	}
	// Array register: parameterized accessor with case statement.
	regName := sanitizeName(r.Name)
	var sb strings.Builder
	fmt.Fprintf(&sb, "accessor %s(i: integer) <=> v: %s\nbegin\n", regName, typeName)
	sb.WriteString("  readonly getter\n    case i of\n")
	for i := r.ArrayMin; i <= r.ArrayMax; i++ {
		fmt.Fprintf(&sb, "      when %d => return _%s;\n", i, arrayName(r.Name, r.ArrayVar, i))
	}
	sb.WriteString("    end;\n  end;\n\n  setter\n    case i of\n")
	for i := r.ArrayMin; i <= r.ArrayMax; i++ {
		fmt.Fprintf(&sb, "      when %d => _%s = v;\n", i, arrayName(r.Name, r.ArrayVar, i))
	}
	sb.WriteString("    end;\n  end;\nend;")
	return sb.String()
}

type fieldPos struct {
	name string
	pos  string
}

// instrFieldPositions computes field positions from regdiagram boxes,
// matching the logic in bundler.py asl_for_instruction_fields.
// Handles split fields (e.g., name<4:1> appearing in multiple boxes).
func instrFieldPositions(fields []InstrField) []fieldPos {
	type entry struct {
		name string
		pos  string       // for simple fields
		parts []struct {  // for split fields
			sliceHi, sliceLo int
			pos              string
		}
	}

	// Ordered unique field names
	var order []string
	entries := make(map[string]*entry)

	for _, f := range fields {
		name := strings.TrimSpace(f.Name)

		var pos string
		if f.Width == 1 {
			pos = strconv.Itoa(f.HiBit)
		} else {
			pos = fmt.Sprintf("%d : ((%d - %d) + 1)", f.HiBit, f.HiBit, f.Width)
		}

		// Check for slice syntax: name<hi:lo> or name<n>
		if idx := strings.IndexByte(name, '<'); idx >= 0 {
			baseName := name[:idx]
			slicePart := name[idx+1 : len(name)-1] // strip < >

			e, ok := entries[baseName]
			if !ok {
				e = &entry{name: baseName}
				entries[baseName] = e
				order = append(order, baseName)
			}

			// Convert existing simple entry to split
			if e.pos != "" {
				e.parts = append(e.parts, struct {
					sliceHi, sliceLo int
					pos              string
				}{0, 0, e.pos})
				e.pos = ""
			}

			var shi, slo int
			if parts := strings.SplitN(slicePart, ":", 2); len(parts) == 2 {
				shi, _ = strconv.Atoi(parts[0])
				slo, _ = strconv.Atoi(parts[1])
			} else {
				shi, _ = strconv.Atoi(slicePart)
				slo = shi
			}
			e.parts = append(e.parts, struct {
				sliceHi, sliceLo int
				pos              string
			}{shi, slo, pos})
			continue
		}

		// Simple identifier
		if _, ok := entries[name]; ok {
			// Duplicate: convert to split field
			e := entries[name]
			if e.pos != "" {
				e.parts = append(e.parts, struct {
					sliceHi, sliceLo int
					pos              string
				}{0, 0, e.pos})
				e.pos = ""
			}
			wStr := strconv.Itoa(f.Width)
			e.parts = append(e.parts, struct {
				sliceHi, sliceLo int
				pos              string
			}{0, 0, wStr + ":0"})
			continue
		}

		entries[name] = &entry{name: name, pos: pos}
		order = append(order, name)
	}

	// Build result
	var result []fieldPos
	for _, name := range order {
		e := entries[name]
		if e.pos != "" {
			result = append(result, fieldPos{name: name, pos: e.pos})
		} else if len(e.parts) > 0 {
			// Sort by slice hi descending
			sort.Slice(e.parts, func(i, j int) bool {
				return e.parts[i].sliceHi > e.parts[j].sliceHi
			})
			var positions []string
			for _, p := range e.parts {
				positions = append(positions, p.pos)
			}
			result = append(result, fieldPos{name: name, pos: strings.Join(positions, ", ")})
		}
	}
	return result
}

func writeIndented(sb *strings.Builder, text string) {
	for _, line := range strings.Split(text, "\n") {
		sb.WriteString("    ")
		sb.WriteString(line)
		sb.WriteString("\n")
	}
}

// validFieldName matches herdtools7 bundler.py RE_FIELD_WITH_SLICES_OPT_V1:
// only allow valid ASL identifiers as bitfield names.
var validFieldName = regexp.MustCompile(`^[a-zA-Z_]\w*$`)

// sanitizeName matches herdtools7 bundler.py sanitise_to_asl_name:
// strip <...> array templates, then replace spaces with underscores.
func sanitizeName(name string) string {
	// Strip <...> substrings (RE_VARIABLE_ARRAY in bundler.py)
	for {
		start := strings.IndexByte(name, '<')
		if start < 0 {
			break
		}
		end := strings.IndexByte(name[start:], '>')
		if end < 0 {
			break
		}
		name = name[:start] + name[start+end+1:]
	}
	name = strings.ReplaceAll(name, " ", "_")
	return name
}

// Instruction holds the extracted pseudocode for one instruction.
type Instruction struct {
	ID         string
	Title      string
	Encodings  []Encoding
	PostDecode string
	Execute    string
}

// Encoding holds the decode pseudocode for one encoding variant.
type Encoding struct {
	Name   string
	Decode string
	Fields []InstrField // bit fields from regdiagram
}

// InstrField is a named field extracted from a regdiagram box.
type InstrField struct {
	Name  string
	HiBit int
	Width int
}

// PseudocodeSection holds one extracted pseudocode section.
type PseudocodeSection struct {
	Name    string
	Section string
	Text    string
}

// xmlNode is a simple tree representation for instruction XML parsing.
// Content is stored as an ordered list of parts: either text strings or
// child element nodes, preserving document order.
type xmlNode struct {
	tag   string
	attrs map[string]string
	parts []any // string or *xmlNode, in document order
}

func (n *xmlNode) children() []*xmlNode {
	var result []*xmlNode
	for _, p := range n.parts {
		if c, ok := p.(*xmlNode); ok {
			result = append(result, c)
		}
	}
	return result
}

func buildTree(decoder *xml.Decoder) (*xmlNode, error) {
	var stack []*xmlNode
	var root *xmlNode

	for {
		tok, err := decoder.Token()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}

		switch t := tok.(type) {
		case xml.StartElement:
			node := &xmlNode{
				tag:   t.Name.Local,
				attrs: make(map[string]string),
			}
			for _, a := range t.Attr {
				node.attrs[a.Name.Local] = a.Value
			}
			if len(stack) > 0 {
				stack[len(stack)-1].parts = append(stack[len(stack)-1].parts, node)
			} else {
				root = node
			}
			stack = append(stack, node)

		case xml.EndElement:
			stack = stack[:len(stack)-1]

		case xml.CharData:
			if len(stack) > 0 {
				stack[len(stack)-1].parts = append(stack[len(stack)-1].parts, string(t))
			}
		}
	}
	return root, nil
}

func (n *xmlNode) find(tag string) *xmlNode {
	for _, p := range n.parts {
		if c, ok := p.(*xmlNode); ok && c.tag == tag {
			return c
		}
	}
	return nil
}

func (n *xmlNode) findAll(tag string) []*xmlNode {
	var result []*xmlNode
	for _, p := range n.parts {
		if c, ok := p.(*xmlNode); ok && c.tag == tag {
			result = append(result, c)
		}
	}
	return result
}

// iterText collects all text content from a node and its descendants
// in document order, skipping element tags (like <a> links in the XML).
func (n *xmlNode) iterText() string {
	var sb strings.Builder
	n.collectText(&sb)
	return sb.String()
}

func (n *xmlNode) collectText(sb *strings.Builder) {
	for _, p := range n.parts {
		switch v := p.(type) {
		case string:
			sb.WriteString(v)
		case *xmlNode:
			v.collectText(sb)
		}
	}
}

// parseInstruction parses an instruction XML file and extracts its pseudocode.
// Returns nil for aliases and non-instruction files.
func parseInstruction(r io.Reader) (*Instruction, error) {
	decoder := xml.NewDecoder(r)
	root, err := buildTree(decoder)
	if err != nil {
		return nil, err
	}
	if root == nil || root.tag != "instructionsection" {
		return nil, nil
	}

	rootType := root.attrs["type"]
	if rootType != "instruction" {
		return nil, nil
	}

	instr := &Instruction{
		ID:    root.attrs["id"],
		Title: root.attrs["title"],
	}

	// Extract execute and postdecode from top-level ps_section
	for _, psSection := range root.findAll("ps_section") {
		for _, ps := range psSection.findAll("ps") {
			for _, pstext := range ps.findAll("pstext") {
				section := pstext.attrs["section"]
				text := strings.TrimSpace(pstext.iterText())
				if text == "" {
					continue
				}
				switch section {
				case "Execute":
					instr.Execute = text
				case "Postdecode":
					instr.PostDecode = text
				}
			}
		}
	}

	// Extract per-encoding-class decode and regdiagram fields
	classes := root.find("classes")
	if classes != nil {
		iclasses := classes.findAll("iclass")
		for _, iclass := range iclasses {
			enc := Encoding{}

			iclassID := iclass.attrs["id"]
			if len(iclasses) > 1 {
				enc.Name = instr.ID + "_" + iclassID
			} else {
				enc.Name = instr.ID
			}

			// Extract fields from regdiagram
			if rd := iclass.find("regdiagram"); rd != nil {
				for _, box := range rd.findAll("box") {
					name := box.attrs["name"]
					if name == "" {
						continue
					}
					hibit, _ := strconv.Atoi(box.attrs["hibit"])
					width := 1
					if w, ok := box.attrs["width"]; ok {
						width, _ = strconv.Atoi(w)
					}
					enc.Fields = append(enc.Fields, InstrField{
						Name:  name,
						HiBit: hibit,
						Width: width,
					})
				}
			}

			// Extract decode pseudocode
			if psSection := iclass.find("ps_section"); psSection != nil {
				if ps := psSection.find("ps"); ps != nil {
					for _, pstext := range ps.findAll("pstext") {
						if pstext.attrs["section"] == "Decode" {
							text := strings.TrimSpace(pstext.iterText())
							if text != "" {
								enc.Decode = text
							}
						}
					}
				}
			}

			instr.Encodings = append(instr.Encodings, enc)
		}
	}

	if instr.Execute == "" && len(instr.Encodings) == 0 {
		return nil, nil
	}

	return instr, nil
}

// parsePseudocodeSections extracts all pseudocode sections from a
// shared_pseudocode.xml file.
func parsePseudocodeSections(r io.Reader) ([]PseudocodeSection, error) {
	decoder := xml.NewDecoder(r)

	var sections []PseudocodeSection

	type state int
	const (
		stateNone state = iota
		statePstext
	)

	var cur state
	var curName, curSection string
	var textBuf strings.Builder

	for {
		tok, err := decoder.Token()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}

		switch t := tok.(type) {
		case xml.StartElement:
			switch t.Name.Local {
			case "ps":
				for _, a := range t.Attr {
					if a.Name.Local == "name" {
						curName = a.Value
					}
				}
			case "pstext":
				cur = statePstext
				textBuf.Reset()
				for _, a := range t.Attr {
					if a.Name.Local == "section" {
						curSection = a.Value
					}
				}
			}

		case xml.EndElement:
			if t.Name.Local == "pstext" && cur == statePstext {
				text := strings.TrimSpace(textBuf.String())
				if text != "" {
					sections = append(sections, PseudocodeSection{
						Name:    curName,
						Section: curSection,
						Text:    text,
					})
				}
				cur = stateNone
			}

		case xml.CharData:
			if cur == statePstext {
				textBuf.Write(t)
			}
		}
	}

	return sections, nil
}

// parseRegisterFile parses a SysReg XML file and extracts register definitions.
func parseRegisterFile(r io.Reader) ([]Register, error) {
	decoder := xml.NewDecoder(r)

	var regs []Register
	var current *Register
	var currentField *RegField
	var seenFields bool
	var fieldsDepth int // nesting depth of <fields> elements
	var inText string   // which element's text we're collecting
	var textBuf strings.Builder
	// Field array expansion state (for field_array_indexes).
	var fieldArrayVar string
	var fieldArrayStart, fieldArrayEnd int
	var fieldArrayElemSize int

	for {
		tok, err := decoder.Token()
		if err == io.EOF {
			break
		}
		if err != nil {
			return nil, err
		}

		switch t := tok.(type) {
		case xml.StartElement:
			switch t.Name.Local {
			case "register":
				reg := Register{Length: 64} // default
				for _, a := range t.Attr {
					if a.Name.Local == "is_register" && a.Value != "True" {
						reg.Length = -1 // mark as not-a-register
					}
				}
				current = &reg
				seenFields = false

			case "reg_short_name":
				if current != nil {
					inText = "reg_short_name"
					textBuf.Reset()
				}

			case "reg_long_name":
				if current != nil {
					inText = "reg_long_name"
					textBuf.Reset()
				}

			case "fields":
				fieldsDepth++
				if current != nil && current.Length > 0 && fieldsDepth == 1 {
					if !seenFields {
						// Use the first <fields> element's length (matches bundler.py).
						seenFields = true
						for _, a := range t.Attr {
							if a.Name.Local == "length" {
								fmt.Sscanf(a.Value, "%d", &current.Length)
							}
						}
					}
					// Start a new fieldset.
					current.Fieldsets = append(current.Fieldsets, nil)
				}

			case "reg_variable":
				if current != nil {
					for _, a := range t.Attr {
						switch a.Name.Local {
						case "variable":
							current.ArrayVar = a.Value
						case "min":
							fmt.Sscanf(a.Value, "%d", &current.ArrayMin)
						case "max":
							fmt.Sscanf(a.Value, "%d", &current.ArrayMax)
						}
					}
				}

			case "bank_text":
				if current != nil {
					inText = "bank_text"
					textBuf.Reset()
				}

			case "field":
				if current != nil && fieldsDepth == 1 {
					currentField = &RegField{MSB: -1, LSB: -1}
					fieldArrayVar = ""
					fieldArrayStart = -1
					fieldArrayEnd = -1
					fieldArrayElemSize = 1
				}

			case "field_array_indexes":
				if currentField != nil {
					for _, a := range t.Attr {
						switch a.Name.Local {
						case "index_variable":
							fieldArrayVar = a.Value
						case "element_size":
							fmt.Sscanf(a.Value, "%d", &fieldArrayElemSize)
						}
					}
				}

			case "field_array_start":
				if currentField != nil {
					inText = "field_array_start"
					textBuf.Reset()
				}

			case "field_array_end":
				if currentField != nil {
					inText = "field_array_end"
					textBuf.Reset()
				}

			case "field_name":
				if currentField != nil && fieldsDepth == 1 {
					inText = "field_name"
					textBuf.Reset()
				}

			case "field_msb":
				if currentField != nil && fieldsDepth == 1 && currentField.MSB < 0 {
					inText = "field_msb"
					textBuf.Reset()
				}

			case "field_lsb":
				if currentField != nil && fieldsDepth == 1 && currentField.LSB < 0 {
					inText = "field_lsb"
					textBuf.Reset()
				}
			}

		case xml.EndElement:
			switch t.Name.Local {
			case "fields":
				fieldsDepth--

			case "register":
				if current != nil && current.Length > 0 && current.Name != "" {
					regs = append(regs, *current)
				}
				current = nil
				fieldsDepth = 0

			case "reg_short_name":
				if inText == "reg_short_name" && current != nil {
					current.Name = strings.TrimSpace(textBuf.String())
					inText = ""
				}

			case "reg_long_name":
				if inText == "reg_long_name" && current != nil {
					current.LongName = strings.TrimSpace(textBuf.String())
					inText = ""
				}

			case "bank_text":
				if inText == "bank_text" && current != nil {
					// Extract banked names from text like
					// "This register is banked between TTBCR and TTBCR_S and TTBCR_NS."
					// Matches herdtools7 bundler.py build_global_variable_declarations.
					text := strings.TrimSpace(textBuf.String())
					baseName := sanitizeName(current.Name)
					re := regexp.MustCompile(regexp.QuoteMeta(baseName) + `_\w+`)
					current.BankedNames = re.FindAllString(text, -1)
					inText = ""
				}

			case "field":
				if currentField != nil && current != nil && currentField.Name != "" && len(current.Fieldsets) > 0 {
					idx := len(current.Fieldsets) - 1
					if fieldArrayVar != "" && fieldArrayStart >= 0 && fieldArrayEnd >= 0 {
						// Expand field array: E<m> with m=2..0, element_size=1
						// becomes E2 at [lsb+2], E1 at [lsb+1], E0 at [lsb+0].
						// Matches herdtools7 bundler.py inline_array_indexes.
						target := fmt.Sprintf("<%s>", fieldArrayVar)
						step := 1
						if fieldArrayStart > fieldArrayEnd {
							step = -1
						}
						for i := fieldArrayStart; ; i += step {
							name := strings.Replace(currentField.Name, target, fmt.Sprintf("%d", i), 1)
							offset := 0
							if step > 0 {
								offset = i - fieldArrayStart
							} else {
								offset = fieldArrayStart - i
							}
							msb := currentField.LSB + (offset+1)*fieldArrayElemSize - 1
							lsb := currentField.LSB + offset*fieldArrayElemSize
							current.Fieldsets[idx] = append(current.Fieldsets[idx], RegField{
								Name: name, MSB: msb, LSB: lsb,
							})
							if i == fieldArrayEnd {
								break
							}
						}
					} else {
						current.Fieldsets[idx] = append(current.Fieldsets[idx], *currentField)
					}
				}
				currentField = nil

			case "field_array_start":
				if inText == "field_array_start" && currentField != nil {
					fmt.Sscanf(strings.TrimSpace(textBuf.String()), "%d", &fieldArrayStart)
					inText = ""
				}

			case "field_array_end":
				if inText == "field_array_end" && currentField != nil {
					fmt.Sscanf(strings.TrimSpace(textBuf.String()), "%d", &fieldArrayEnd)
					inText = ""
				}

			case "field_name":
				if inText == "field_name" && currentField != nil {
					name := strings.TrimSpace(textBuf.String())
					if name != "IMPLEMENTATION DEFINED" {
						currentField.Name = name
					}
					inText = ""
				}

			case "field_msb":
				if inText == "field_msb" && currentField != nil {
					fmt.Sscanf(strings.TrimSpace(textBuf.String()), "%d", &currentField.MSB)
					inText = ""
				}

			case "field_lsb":
				if inText == "field_lsb" && currentField != nil {
					fmt.Sscanf(strings.TrimSpace(textBuf.String()), "%d", &currentField.LSB)
					inText = ""
				}
			}

		case xml.CharData:
			if inText != "" {
				textBuf.Write(t)
			}
		}
	}

	return regs, nil
}
