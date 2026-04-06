// RUN: %aslkit --parse %s
constant msg = "old pond\n\tfrog\tleaps in\nwater's\tsound";
func main () => integer begin println(msg); return 0; end;
