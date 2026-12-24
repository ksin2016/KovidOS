#include <stdint.h>

#define VGA_WIDTH 80
#define VGA_HEIGHT 25
#define CMD_MAX 512

uint16_t* const VGA_MEMORY = (uint16_t*)0xB8000;
int term_row = 0, term_col = 0;
uint8_t term_color = 0x0A;

char cmd_buffer[CMD_MAX];
char last_cmd[CMD_MAX];
int cmd_len = 0;
volatile int cmd_ready = 0;
int shift_pressed = 0, caps_lock = 0;
volatile int edit_mode = 0, esc_pressed = 0, any_key = 0;
volatile uint8_t last_scancode = 0;

volatile uint32_t timer_ticks = 0;
uint32_t heap_current = 0x200000, heap_used = 0;

extern void gdt_flush(uint32_t);
extern void idt_load(uint32_t);
extern void timer_handler_int(void);
extern void keyboard_handler_int(void);
extern uint8_t inb(uint16_t port);
extern void outb(uint16_t port, uint8_t data);


static inline void outl(uint16_t port, uint32_t val) {
    asm volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint32_t inl(uint16_t port) {
    uint32_t ret;
    asm volatile("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

void term_putchar(char c);
void term_print(const char* str);

int strcmp(const char* s1, const char* s2) {
    int i = 0;
    while (s1[i] && s2[i]) {
        if (s1[i] != s2[i]) return 1;
        i++;
    }
    return (s1[i] == s2[i]) ? 0 : 1;
}

int strncmp(const char* s1, const char* s2, int n) {
    for (int i = 0; i < n; i++) {
        if (s1[i] != s2[i]) return 1;
        if (s1[i] == '\0') return 0;
    }
    return 0;
}

void print_uint(uint32_t num) {
    if (num == 0) { term_putchar('0'); return; }
    char buf[16]; int i = 0;
    while (num > 0) { buf[i++] = '0' + (num % 10); num /= 10; }
    while (i > 0) term_putchar(buf[--i]);
}

void print_int(int num) {
    if (num < 0) { term_putchar('-'); num = -num; }
    print_uint((uint32_t)num);
}

void print_hex(uint32_t num) {
    const char hex[] = "0123456789ABCDEF";
    term_print("0x");
    for (int i = 28; i >= 0; i -= 4) term_putchar(hex[(num >> i) & 0x0F]);
}

void print_hex_byte(uint8_t num) {
    const char hex[] = "0123456789ABCDEF";
    term_putchar(hex[(num >> 4) & 0x0F]);
    term_putchar(hex[num & 0x0F]);
}
void sleep_ticks(uint32_t ticks) {
    uint32_t end = timer_ticks + ticks;
    while (timer_ticks < end) asm volatile("hlt");
}

void beep(uint32_t freq, uint32_t ticks) {
    uint32_t div = 1193180 / freq;
    outb(0x43, 0xB6);
    outb(0x42, (uint8_t)div);
    outb(0x42, (uint8_t)(div >> 8));
    outb(0x61, inb(0x61) | 3);
    sleep_ticks(ticks);
    outb(0x61, inb(0x61) & 0xFC);
}

void* kmalloc(uint32_t size) {
    if (size % 4 != 0) size += 4 - (size % 4);
    uint32_t addr = heap_current;
    heap_current += size; heap_used += size;
    return (void*)addr;
}

uint16_t make_vga(char c, uint8_t color) { return (uint16_t)(uint8_t)c | ((uint16_t)(uint8_t)color << 8); }

void update_hw_cursor(void) {
    uint16_t pos = term_row * VGA_WIDTH + term_col;
    outb(0x3D4, 0x0F); outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E); outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

void draw_status_bar(void) {
    const char* title = " KovidOS | [F1]Help [F2]Sys [F3]GUI [F4]Tasks [F5]Mat [F6]Clr | Up: ";
    int col = 0;
    while (title[col]) { VGA_MEMORY[col] = make_vga(title[col], 0x1F); col++; }
    uint32_t sec = timer_ticks / 100;
    char buf[12]; int i = 0;
    if (sec == 0) buf[i++] = '0';
    else while (sec > 0) { buf[i++] = '0' + (sec % 10); sec /= 10; }
    while (i > 0) VGA_MEMORY[col++] = make_vga(buf[--i], 0x1E);
    VGA_MEMORY[col++] = make_vga('s', 0x1E);
    while (col < VGA_WIDTH) VGA_MEMORY[col++] = make_vga(' ', 0x1F);
}


void term_clear(void) {
    for (int i = VGA_WIDTH; i < VGA_WIDTH * VGA_HEIGHT; i++) VGA_MEMORY[i] = make_vga(' ', term_color);
    term_row = 1; term_col = 0;
    draw_status_bar(); update_hw_cursor();
}

void term_scroll(void) {
    for (int r = 2; r < VGA_HEIGHT; r++)
        for (int c = 0; c < VGA_WIDTH; c++)
            VGA_MEMORY[(r - 1) * VGA_WIDTH + c] = VGA_MEMORY[r * VGA_WIDTH + c];
    for (int c = 0; c < VGA_WIDTH; c++)
        VGA_MEMORY[(VGA_HEIGHT - 1) * VGA_WIDTH + c] = make_vga(' ', term_color);
    term_row = VGA_HEIGHT - 1;
    draw_status_bar();
}

void term_putchar(char c) {
    if (c == '\n') { term_col = 0; term_row++; }
    else if (c == '\b') {
        if (term_col > 0) { term_col--; VGA_MEMORY[term_row * VGA_WIDTH + term_col] = make_vga(' ', term_color); }
    } else {
        VGA_MEMORY[term_row * VGA_WIDTH + term_col] = make_vga(c, term_color);
        if (++term_col >= VGA_WIDTH) { term_col = 0; term_row++; }
    }
    if (term_row >= VGA_HEIGHT) term_scroll();
    update_hw_cursor();
}

void term_print(const char* str) { for (int i = 0; str[i]; i++) term_putchar(str[i]); }
void print_prompt(void) { term_color = 0x0A; term_print("KovidOS> "); term_color = 0x0F; }

void run_calc(const char* e) {
    int i = 0, a = 0, b = 0, na = 0, nb = 0;
    while (e[i] == ' ') i++;
    if (e[i] == '-') { na = 1; i++; }
    if (e[i] < '0' || e[i] > '9') { term_print("Usage: calc <n1> <+|-|*|/> <n2>\n"); return; }
    while (e[i] >= '0' && e[i] <= '9') a = a * 10 + (e[i++] - '0');
    if (na) a = -a;
    while (e[i] == ' ') i++;
    char op = e[i++];
    while (e[i] == ' ') i++;
    if (e[i] == '-') { nb = 1; i++; }
    if (e[i] < '0' || e[i] > '9') { term_print("Usage: calc <n1> <+|-|*|/> <n2>\n"); return; }
    while (e[i] >= '0' && e[i] <= '9') b = b * 10 + (e[i++] - '0');
    if (nb) b = -b;
    term_print("Result: "); term_color = 0x0E;
    if (op == '+') print_int(a + b);
    else if (op == '-') print_int(a - b);
    else if (op == '*') print_int(a * b);
    else if (op == '/') b ? print_int(a / b) : term_print("Err: Div by 0");
    else term_print("Bad operator");
    term_color = 0x0F; term_print("\n");
}

struct RamFile {
    char name[24];
    char* data;
    int used;
};
struct RamFile ram_fs[8];
int game_secret = 0;

uint8_t cmos_read(uint8_t reg) {
    outb(0x70, reg);
    uint8_t val = inb(0x71);
    return ((val / 16) * 10) + (val & 0x0F); // Convert BCD to binary
}

void cmd_time(void) {
    uint8_t sec = cmos_read(0x00);
    uint8_t min = cmos_read(0x02);
    uint8_t hr  = cmos_read(0x04);
    term_print("Hardware RTC Clock (UTC): ");
    term_color = 0x0E;
    if (hr < 10) term_putchar('0'); print_uint(hr); term_putchar(':');
    if (min < 10) term_putchar('0'); print_uint(min); term_putchar(':');
    if (sec < 10) term_putchar('0'); print_uint(sec);
    term_color = 0x0F; term_print("\n");
}

void cmd_write(const char* args) {
    char fname[24]; int i = 0, j = 0;
    while (args[i] == ' ') i++;
    while (args[i] && args[i] != ' ' && j < 23) fname[j++] = args[i++];
    fname[j] = 0;
    while (args[i] == ' ') i++;
    if (!fname[0] || !args[i]) { term_print("Usage: write <file> <text>\n"); return; }
    int slot = -1;
    for (int k = 0; k < 8; k++) {
        if (ram_fs[k].used && !strcmp(ram_fs[k].name, fname)) { slot = k; break; }
        if (!ram_fs[k].used && slot == -1) slot = k;
    }
    if (slot == -1) { term_print("RAM-FS Full (max 8 files)\n"); return; }
    int len = 0; while (args[i + len]) len++;
    char* buf = (char*)kmalloc(len + 1);
    for (int k = 0; k <= len; k++) buf[k] = args[i + k];
    for (int k = 0; k <= j; k++) ram_fs[slot].name[k] = fname[k];
    ram_fs[slot].data = buf; ram_fs[slot].used = 1;
    term_print("Saved file to RAM-FS!\n");
}

void cmd_ls(void) {
    term_print("RAM-FS Files: ");
    int count = 0;
    for (int k = 0; k < 8; k++) {
        if (ram_fs[k].used) { term_print(ram_fs[k].name); term_print("  "); count++; }
    }
    if (!count) term_print("(empty - use 'write <file> <text>')");
    term_print("\n");
}

void cmd_cat(const char* fname) {
    while (*fname == ' ') fname++;
    for (int k = 0; k < 8; k++) {
        if (ram_fs[k].used && !strcmp(ram_fs[k].name, fname)) {
            term_color = 0x0E; term_print(ram_fs[k].data); term_color = 0x0F; term_print("\n");
            return;
        }
    }
    term_print("File not found.\n");
}

void cmd_theme(const char* t) {
    while (*t == ' ') t++;
    uint8_t c = 0x0F;
    if (!strcmp(t, "matrix")) c = 0x0A;
    else if (!strcmp(t, "blue")) c = 0x1F;
    else if (!strcmp(t, "amber")) c = 0x0E;
    else if (!strcmp(t, "classic")) c = 0x0F;
    else { term_print("Themes: matrix | blue | amber | classic\n"); return; }
    term_color = c;
    for (int i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) {
        char ch = VGA_MEMORY[i] & 0xFF;
        VGA_MEMORY[i] = make_vga(ch, c);
    }
}

void cmd_guess(const char* arg) {
    while (*arg == ' ') arg++;
    if (!game_secret) game_secret = (timer_ticks % 50) + 1;
    if (!*arg) { term_print("Guess a number (1-50)! Type: guess <num>\n"); return; }
    int g = 0, i = 0;
    while (arg[i] >= '0' && arg[i] <= '9') g = g * 10 + (arg[i++] - '0');
    if (g < game_secret) term_print("Too LOW! Try higher.\n");
    else if (g > game_secret) term_print("Too HIGH! Try lower.\n");
    else {
        term_color = 0x0E; term_print("JACKPOT! You guessed it!\n"); term_color = 0x0F;
        beep(659, 10); beep(784, 15); game_secret = 0;
    }
}


void cmd_edit(const char* fname) {
    while (*fname == ' ') fname++;
    if (!*fname) { term_print("Usage: edit <filename>\n"); return; }
    term_clear();
    term_color = 0x1F;
    term_print(" KovidOS Editor - Editing: ");
    term_print(fname);
    term_print("  [Press ESC to Save & Exit]               \n");
    term_color = 0x0F;

    cmd_len = 0;
    esc_pressed = 0;
    edit_mode = 1;
    while (!esc_pressed) {
        asm volatile("hlt");
    }
    edit_mode = 0;
    cmd_buffer[cmd_len] = 0;

    int slot = -1;
    for (int k = 0; k < 8; k++) {
        if (ram_fs[k].used && !strcmp(ram_fs[k].name, fname)) { slot = k; break; }
        if (!ram_fs[k].used && slot == -1) slot = k;
    }
    if (slot != -1) {
        char* buf = (char*)kmalloc(cmd_len + 1);
        for (int k = 0; k <= cmd_len; k++) buf[k] = cmd_buffer[k];
        int j = 0;
        while (fname[j] && j < 23) { ram_fs[slot].name[j] = fname[j]; j++; }
        ram_fs[slot].name[j] = 0;
        ram_fs[slot].data = buf;
        ram_fs[slot].used = 1;
    }
    term_clear();
    term_print("Saved '"); term_print(fname); term_print("' (");
    print_uint(cmd_len); term_print(" bytes)!\n");
}

void cmd_bench(void) {
    term_print("Running 20,000,000 CPU loop iterations...\n");
    uint32_t start = timer_ticks;
    volatile uint32_t sink = 0;
    for (uint32_t i = 0; i < 20000000; i++) {
        sink += i;
    }
    uint32_t elapsed_ms = (timer_ticks - start) * 10;
    term_print("Completed in: ");
    term_color = 0x0E;
    print_uint(elapsed_ms);
    term_color = 0x0F;
    term_print(" ms\n");
}

void cmd_matrix(void) {
    int drops[80];
    uint32_t seed = timer_ticks + 1337;
    for (int x = 0; x < 80; x++) {
        seed = seed * 1664525 + 1013904223;
        drops[x] = (seed % 25);
    }
    term_clear();
    any_key = 0;
    while (!any_key) {
        for (int x = 0; x < 80; x++) {
            int y = drops[x];
            if (y >= 0 && y < 25) {
                seed = seed * 1664525 + 1013904223;
                char ch = 33 + (seed % 90);
                VGA_MEMORY[y * 80 + x] = make_vga(ch, 0x0F);
                if (y > 0) VGA_MEMORY[(y - 1) * 80 + x] = make_vga(ch, 0x0A);
                if (y > 6) VGA_MEMORY[(y - 7) * 80 + x] = make_vga(' ', 0x00);
            }
            drops[x]++;
            if (drops[x] > 32) drops[x] = 0;
        }
        sleep_ticks(4);
    }
    term_color = 0x0F;
    term_clear();
}

void cmd_shutdown(void) {
    term_print("Powering off hardware...\n");
    outb(0x604, 0x00); // QEMU / Bochs ACPI shutdown
    asm volatile("outw %0, %1" : : "a"((uint16_t)0x2000), "Nd"((uint16_t)0x604));
    asm volatile("outw %0, %1" : : "a"((uint16_t)0x2000), "Nd"((uint16_t)0xB004));
    asm volatile("cli; hlt");
}


uint32_t pci_read(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t address = (uint32_t)((bus << 16) | (slot << 11) | (func << 8) | (offset & 0xFC) | 0x80000000);
    outl(0xCF8, address);
    return inl(0xCFC);
}

void cmd_pci(void) {
    term_color = 0x0B;
    term_print("Scanning PCI Hardware Bus (Ports 0xCF8/0xCFC):\n");
    term_color = 0x0F;
    int found = 0;
    for (uint8_t slot = 0; slot < 32; slot++) {
        uint32_t id = pci_read(0, slot, 0, 0);
        uint16_t vendor = id & 0xFFFF;
        uint16_t device = (id >> 16) & 0xFFFF;
        if (vendor != 0xFFFF && vendor != 0x0000) {
            term_print("  Slot "); print_uint(slot);
            term_print(" -> Vendor: "); term_color = 0x0E; print_hex(vendor);
            term_color = 0x0F; term_print(" | Device: "); print_hex(device);
            if (vendor == 0x8086) term_print(" (Intel)");
            else if (vendor == 0x1234) term_print(" (QEMU VGA)");
            else if (vendor == 0x10EC) term_print(" (Realtek)");
            term_print("\n");
            found++;
        }
    }
    term_print("Total PCI Devices Detected: "); print_uint(found); term_print("\n");
}

void cmd_ramsize(void) {
    outb(0x70, 0x30); uint8_t low = inb(0x71);
    outb(0x70, 0x31); uint8_t high = inb(0x71);
    uint32_t ext_kb = low | (high << 8);
    uint32_t total_mb = (ext_kb + 1024) / 1024;
    term_print("CMOS Extended RAM: "); term_color = 0x0E;
    print_uint(ext_kb); term_print(" KB (~"); print_uint(total_mb); term_print(" MB base map)\n");
    term_color = 0x0F;
}

void cmd_piano(void) {
    term_color = 0x0E;
    term_print("KovidOS Synth Active! Press keys [A S D F G H J K] to play notes, [ESC] to exit.\n");
    term_color = 0x0F;
    esc_pressed = 0;
    last_scancode = 0;
    while (!esc_pressed) {
        uint8_t sc = last_scancode;
        last_scancode = 0;
        if (sc == 0x1E) { term_print("C4 "); beep(261, 10); }
        else if (sc == 0x1F) { term_print("D4 "); beep(293, 10); }
        else if (sc == 0x20) { term_print("E4 "); beep(329, 10); }
        else if (sc == 0x21) { term_print("F4 "); beep(349, 10); }
        else if (sc == 0x22) { term_print("G4 "); beep(392, 10); }
        else if (sc == 0x23) { term_print("A4 "); beep(440, 10); }
        else if (sc == 0x24) { term_print("B4 "); beep(493, 10); }
        else if (sc == 0x25) { term_print("C5 "); beep(523, 10); }
        asm volatile("hlt");
    }
    term_print("\nExited Piano Synth.\n");
}

// VGA Register dumps for switching between Mode 13h (320x200x256) and Mode 03h (80x25 Text)
unsigned char g_320x200x256[] = {
    0x63, 0x03, 0x01, 0x0F, 0x00, 0x0E, 0x5F, 0x4F, 0x50, 0x82, 0x54, 0x80, 0xBF, 0x1F,
    0x00, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x9C, 0x0E, 0x8F, 0x28, 0x40, 0x96,
    0xB9, 0xA3, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x0F, 0xFF, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
    0x41, 0x00, 0x0F, 0x00, 0x00
};

unsigned char g_80x25_text[] = {
    0x67, 0x03, 0x00, 0x03, 0x00, 0x02, 0x5F, 0x4F, 0x50, 0x82, 0x55, 0x81, 0xBF, 0x1F,
    0x00, 0x4F, 0x0D, 0x0E, 0x00, 0x00, 0x00, 0x50, 0x9C, 0x0E, 0x8F, 0x28, 0x1F, 0x96,
    0xB9, 0xA3, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x0E, 0x00, 0xFF, 0x00, 0x01,
    0x02, 0x03, 0x04, 0x05, 0x14, 0x07, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
    0x0C, 0x00, 0x0F, 0x08, 0x00
};

void vga_write_regs(unsigned char* regs) {
    outb(0x3C2, *regs++);
    for (uint8_t i = 0; i < 5; i++) { outb(0x3C4, i); outb(0x3C5, *regs++); }
    outb(0x3D4, 0x03); outb(0x3D5, inb(0x3D5) | 0x80);
    outb(0x3D4, 0x11); outb(0x3D5, inb(0x3D5) & ~0x80);
    regs[0x03] |= 0x80; regs[0x11] &= ~0x80;
    for (uint8_t i = 0; i < 25; i++) { outb(0x3D4, i); outb(0x3D5, *regs++); }
    for (uint8_t i = 0; i < 9; i++) { outb(0x3CE, i); outb(0x3CF, *regs++); }
    for (uint8_t i = 0; i < 21; i++) { inb(0x3DA); outb(0x3C0, i); outb(0x3C0, *regs++); }
    inb(0x3DA); outb(0x3C0, 0x20);
}


uint8_t saved_vga_font[8192];

void vga_font_op(int save) {
    outb(0x3CE, 0x04); uint8_t gc4 = inb(0x3CF);
    outb(0x3CE, 0x05); uint8_t gc5 = inb(0x3CF);
    outb(0x3CE, 0x06); uint8_t gc6 = inb(0x3CF);
    outb(0x3CE, 0x04); outb(0x3CF, 0x02); // Read from Plane 2!
    outb(0x3C4, 0x02); uint8_t sq2 = inb(0x3C5);
    outb(0x3C4, 0x04); uint8_t sq4 = inb(0x3C5);

    outb(0x3C4, 0x02); outb(0x3C5, 0x04); // Select Plane 2
    outb(0x3C4, 0x04); outb(0x3C5, 0x06); // Sequential addressing
    outb(0x3CE, 0x05); outb(0x3CF, 0x00); // Read/Write mode 0
    outb(0x3CE, 0x06); outb(0x3CF, 0x04); // Map at 0xA0000 (64KB)

    uint8_t* plane2 = (uint8_t*)0xA0000;
    for (int i = 0; i < 8192; i++) {
        if (save) saved_vga_font[i] = plane2[i];
        else plane2[i] = saved_vga_font[i];
    }

    outb(0x3C4, 0x02); outb(0x3C5, sq2);
    outb(0x3C4, 0x04); outb(0x3C5, sq4);
    outb(0x3CE, 0x05); outb(0x3CF, gc5);
    outb(0x3CE, 0x04); outb(0x3CF, gc4);
    outb(0x3CE, 0x06); outb(0x3CF, gc6);
}

void cmd_gui(void) {
    vga_font_op(1);
    vga_write_regs(g_320x200x256);
    uint8_t* gfx = (uint8_t*)0xA0000;

    // Draw 256-color rainbow gradient background
    for (int y = 0; y < 200; y++) {
        for (int x = 0; x < 320; x++) {
            gfx[y * 320 + x] = (x + y) & 0xFF;
        }
    }

    // Animate a bouncing white/cyan graphics box until any key is pressed!
    int bx = 40, by = 40, dx = 3, dy = 2;
    any_key = 0;
    while (!any_key) {
        // Erase old box
        for (int y = by; y < by + 24; y++)
            for (int x = bx; x < bx + 36; x++)
                gfx[y * 320 + x] = (x + y) & 0xFF;

        bx += dx; by += dy;
        if (bx <= 2 || bx >= 280) dx = -dx;
        if (by <= 2 || by >= 172) dy = -dy;

        // Draw new bright box
        for (int y = by; y < by + 24; y++)
            for (int x = bx; x < bx + 36; x++)
                gfx[y * 320 + x] = 15; // Pure white

        sleep_ticks(2);
    }

    // Restore 80x25 text mode cleanly
    vga_write_regs(g_80x25_text);
    vga_font_op(0);
    term_clear();
    term_print("Returned from VGA Mode 13h (320x200x256 Pixel Graphics)!\n");
}


volatile int preempt_active = 0;
volatile uint32_t preempt_a_count = 0;
volatile uint32_t preempt_b_count = 0;

// Real Preemptive Worker Thread 1 (runs independently via PIT IRQ0 context switch!)
void preempt_worker_1(void) {
    const char spin[] = "|/-\\";
    while (1) {
        preempt_a_count++;
        if (preempt_active && (preempt_a_count % 50000 == 0)) {
            uint32_t steps = preempt_a_count / 50000;
            VGA_MEMORY[8 * 80 + 2]  = make_vga('[', 0x0A);
            VGA_MEMORY[8 * 80 + 3]  = make_vga('T', 0x0A);
            VGA_MEMORY[8 * 80 + 4]  = make_vga('1', 0x0A);
            VGA_MEMORY[8 * 80 + 5]  = make_vga(']', 0x0A);
            VGA_MEMORY[8 * 80 + 7]  = make_vga(spin[steps % 4], 0x0F);
        }
    }
}

// Real Preemptive Worker Thread 2 (runs independently via PIT IRQ0 context switch!)
void preempt_worker_2(void) {
    const char spin[] = "oO0O";
    while (1) {
        preempt_b_count++;
        if (preempt_active && (preempt_b_count % 50000 == 0)) {
            uint32_t steps = preempt_b_count / 50000;
            VGA_MEMORY[10 * 80 + 2] = make_vga('[', 0x0E);
            VGA_MEMORY[10 * 80 + 3] = make_vga('T', 0x0E);
            VGA_MEMORY[10 * 80 + 4] = make_vga('2', 0x0E);
            VGA_MEMORY[10 * 80 + 5] = make_vga(']', 0x0E);
            VGA_MEMORY[10 * 80 + 7] = make_vga(spin[steps % 4], 0x0F);
        }
    }
}

uint32_t task_esp[3];
int current_task = 0;

void init_preempt_tasks(void) {
    // Allocate two 4KB stacks from kernel heap for Thread 1 and Thread 2
    uint32_t* stack1 = (uint32_t*)((uint32_t)kmalloc(4096) + 4096);
    *(--stack1) = 0x202;                        // EFLAGS (Interrupts enabled)
    *(--stack1) = 0x08;                         // CS (Kernel Code Segment)
    *(--stack1) = (uint32_t)preempt_worker_1;   // EIP (Entry point)
    for (int i = 0; i < 8; i++) *(--stack1) = 0;// EAX, ECX, EDX, EBX, ESP, EBP, ESI, EDI
    task_esp[1] = (uint32_t)stack1;

    uint32_t* stack2 = (uint32_t*)((uint32_t)kmalloc(4096) + 4096);
    *(--stack2) = 0x202;
    *(--stack2) = 0x08;
    *(--stack2) = (uint32_t)preempt_worker_2;
    for (int i = 0; i < 8; i++) *(--stack2) = 0;
    task_esp[2] = (uint32_t)stack2;
}

void cmd_preempt(void) {
    term_clear();
    term_color = 0x0B;
    term_print("==================================================\n");
    term_print("   KovidOS - Preemptive Hardware Context Switcher \n");
    term_print("==================================================\n\n");
    term_color = 0x0F;
    term_print("PIT IRQ0 is switching CPU stacks (ESP) between 3 threads!\n");
    term_print("Press [ESC] to stop preemptive threads.\n\n");

    init_preempt_tasks();
    preempt_a_count = 0;
    preempt_b_count = 0;
    esc_pressed = 0;
    preempt_active = 1;

    while (!esc_pressed) {
        term_row = 13; term_col = 2; term_color = 0x0B;
        term_print("Thread 1 Cycles: "); print_uint(preempt_a_count / 1000); term_print("K   ");
        term_row = 14; term_col = 2; term_color = 0x0E;
        term_print("Thread 2 Cycles: "); print_uint(preempt_b_count / 1000); term_print("K   ");
        asm volatile("hlt");
    }

    preempt_active = 0;
    current_task = 0;
    term_color = 0x0F;
    term_clear();
    term_print("Preemptive threads terminated cleanly.\n");
}


void print_kovid_logo(void) {
    term_color = 0x0B; term_print("                  -`                  \n");
    term_color = 0x0B; term_print("                 .o+`                 ");
    term_color = 0x0E; term_print("kovid@kovidos\n");

    term_color = 0x0B; term_print("                `ooo/                 ");
    term_color = 0x0F; term_print("-------------\n");

    term_color = 0x09; term_print("               `+oooo:                ");
    term_color = 0x09; term_print("OS: "); term_color = 0x0F; term_print("KovidOS x86 Bare-Metal\n");

    term_color = 0x09; term_print("              `+oooooo:               ");
    term_color = 0x09; term_print("Author: "); term_color = 0x0F; term_print("Kovid (Age 10)\n");

    term_color = 0x09; term_print("              -+oooooo+:              ");
    term_color = 0x09; term_print("Kernel: "); term_color = 0x0F; term_print("Ring-0 Preemptive + GDT/IDT\n");

    term_color = 0x09; term_print("            `/:-:++oooo+:             ");
    term_color = 0x09; term_print("Display: "); term_color = 0x0F; term_print("VGA 80x25 & 320x200x256 GUI\n");

    term_color = 0x0C; term_print("           `/++++/+++++++:            ");
    term_color = 0x0C; term_print("Memory: "); term_color = 0x0F; term_print("kmalloc Heap @ 0x00200000\n");

    term_color = 0x0C; term_print("          `/++++++++++++++:           ");
    term_color = 0x0C; term_print("Drivers: "); term_color = 0x0F; term_print("PS/2, PIT 100Hz, PCI, RTC, Spkr\n");

    term_color = 0x0C; term_print("         `/+++ooooooooooooo/`         ");
    term_color = 0x0C; term_print("Hotkeys: "); term_color = 0x0F; term_print("[F1]Help [F2]Sys [F3]GUI\n");

    term_color = 0x0C; term_print("        ./ooosssso++osssssso+`        ");
    term_color = 0x0F; term_print("         [F4]Tasks [F5]Mat [F6]Clr\n");

    term_color = 0x04; term_print("       .oossssso-````/ossssss+`       \n");
    term_color = 0x04; term_print("      -osssssso.      :ssssssso.      \n");
    term_color = 0x04; term_print("     :osssssss/        osssso+++.     \n");
    term_color = 0x04; term_print("    /ossssssss/        +ssssooo/-     \n");
    term_color = 0x04; term_print("  `/ossssso+/:-        -:/+osssso+-   \n");
    term_color = 0x04; term_print(" `+sso+:-`                 `.-/+oso:  \n");
    term_color = 0x04; term_print("`++:.                           `-/+/ \n");
    term_color = 0x04; term_print(".`                                 `/ \n\n");
    term_color = 0x0F;
}

void execute_command(const char* cmd) {
    if (!cmd[0]) return;
    else if (!strcmp(cmd, "help")) {
        term_color = 0x0B;
        term_print("+--------------------------------------------------------------------------+\n");
        term_print("|                        KovidOS Command Reference                         |\n");
        term_print("+--------------------------------------------------------------------------+\n");
        term_color = 0x0E; term_print(" [HARDWARE] ");
        term_color = 0x0F; term_print("sysinfo | cpuinfo | pci | ramsize | time | uptime | bench\n");
        term_color = 0x0A; term_print(" [KERNEL]   ");
        term_color = 0x0F; term_print("tasks   | preempt | memtest | memdump | clear | reboot | shutdown\n");
        term_color = 0x0D; term_print(" [FILES]    ");
        term_color = 0x0F; term_print("ls      | write <file> <txt> | edit <file> | cat <file>\n");
        term_color = 0x0C; term_print(" [MEDIA]    ");
        term_color = 0x0F; term_print("gui     | matrix  | theme <name> | piano | beep | calc | guess\n");
        term_color = 0x0B;
        term_print("+--------------------------------------------------------------------------+\n");
    } else if (!strcmp(cmd, "sysinfo")) {
        print_kovid_logo();
    } else if (!strcmp(cmd, "cpuinfo")) {
        uint32_t ebx, ecx, edx; char v[13];
        asm volatile("cpuid" : "=b"(ebx), "=d"(edx), "=c"(ecx) : "a"(0));
        *(uint32_t*)&v[0] = ebx; *(uint32_t*)&v[4] = edx; *(uint32_t*)&v[8] = ecx; v[12] = 0;
        term_print("CPU Vendor: "); term_color = 0x0E; term_print(v); term_color = 0x0F; term_print("\n");
    } else if (!strcmp(cmd, "pci")) cmd_pci();
    else if (!strcmp(cmd, "ramsize")) cmd_ramsize();
    else if (!strcmp(cmd, "piano")) cmd_piano();
    else if (!strcmp(cmd, "gui")) cmd_gui();
    else if (!strcmp(cmd, "preempt")) cmd_preempt();
    else if (!strcmp(cmd, "pci")) cmd_pci();
    else if (!strcmp(cmd, "ramsize")) cmd_ramsize();
    else if (!strcmp(cmd, "piano")) cmd_piano();
    else if (!strcmp(cmd, "gui")) cmd_gui();
    else if (!strcmp(cmd, "preempt")) cmd_preempt();
    else if (!strcmp(cmd, "uptime")) {
        term_print("Uptime: "); print_uint(timer_ticks / 100); term_print("s\n");
    } else if (!strcmp(cmd, "memtest")) {
        void* p = kmalloc(64);
        term_print("kmalloc(64) -> "); print_hex((uint32_t)p);
        term_print(" (Used: "); print_uint(heap_used); term_print("B)\n");
    } else if (!strcmp(cmd, "memdump")) {
        uint8_t* p = (uint8_t*)0xB8000;
        for (int i = 0; i < 16; i++) { print_hex_byte(p[i]); term_putchar(' '); }
        term_print("\n");
    } else if (!strncmp(cmd, "calc ", 5)) run_calc(cmd + 5);
    else if (!strcmp(cmd, "calc")) term_print("Usage: calc 12 + 8  (supports + - * /)\n");
    else if (!strcmp(cmd, "beep")) {
        term_print("Playing melody: C5 "); beep(523, 15);
        term_print("E5 "); beep(659, 15);
        term_print("G5!\n"); beep(784, 25);
    }
    else if (!strcmp(cmd, "time")) cmd_time();
    else if (!strcmp(cmd, "ls")) cmd_ls();
    else if (!strncmp(cmd, "write ", 6)) cmd_write(cmd + 6);
    else if (!strncmp(cmd, "cat ", 4)) cmd_cat(cmd + 4);
    else if (!strncmp(cmd, "theme ", 6)) cmd_theme(cmd + 6);
    else if (!strcmp(cmd, "theme")) cmd_theme("");
    else if (!strncmp(cmd, "guess ", 6)) cmd_guess(cmd + 6);
    else if (!strcmp(cmd, "guess")) cmd_guess("");
    else if (!strcmp(cmd, "clear")) term_clear();
    else if (!strcmp(cmd, "reboot")) outb(0x64, 0xFE);
    else if (!strncmp(cmd, "edit ", 5)) cmd_edit(cmd + 5);
    else if (!strcmp(cmd, "edit")) cmd_edit("");
    else if (!strcmp(cmd, "bench")) cmd_bench();
    else if (!strcmp(cmd, "matrix")) cmd_matrix();
    else if (!strcmp(cmd, "shutdown")) cmd_shutdown();
    else { term_color = 0x0C; term_print("Unknown command\n"); term_color = 0x0F; }
}

struct gdt_entry { uint16_t l_low, b_low; uint8_t b_mid, acc, gran, b_high; } __attribute((packed));
struct gdt_ptr { uint16_t limit; uint32_t base; } __attribute((packed));
struct gdt_entry gdt[3]; struct gdt_ptr gp;

void gdt_set(int n, uint32_t b, uint32_t l, uint8_t a, uint8_t g) {
    gdt[n].b_low = b & 0xFFFF; gdt[n].b_mid = (b >> 16) & 0xFF; gdt[n].b_high = (b >> 24) & 0xFF;
    gdt[n].l_low = l & 0xFFFF; gdt[n].gran = ((l >> 16) & 0x0F) | (g & 0xF0); gdt[n].acc = a;
}

void gdt_install(void) {
    gp.limit = sizeof(gdt) - 1; gp.base = (uint32_t)&gdt;
    gdt_set(0, 0, 0, 0, 0); gdt_set(1, 0, 0xFFFFFFFF, 0x9A, 0xCF); gdt_set(2, 0, 0xFFFFFFFF, 0x92, 0xCF);
    gdt_flush((uint32_t)&gp);
}

struct idt_entry { uint16_t b_low, sel; uint8_t zero, flags; uint16_t b_high; } __attribute((packed));
struct idt_ptr { uint16_t limit; uint32_t base; } __attribute((packed));
struct idt_entry idt[256]; struct idt_ptr idtp;

void idt_set(uint8_t n, uint32_t b, uint16_t s, uint8_t f) {
    idt[n].b_low = b & 0xFFFF; idt[n].b_high = (b >> 16) & 0xFFFF; idt[n].sel = s; idt[n].zero = 0; idt[n].flags = f;
}

void timer_handler_main(void) { timer_ticks++; if (!preempt_active && timer_ticks % 100 == 0) draw_status_bar(); outb(0x20, 0x20); }

void idt_install(void) {
    idtp.limit = sizeof(idt) - 1; idtp.base = (uint32_t)&idt;
    for (int i = 0; i < 256; i++) idt_set(i, 0, 0, 0);
    outb(0x20, 0x11); outb(0xA0, 0x11); outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02); outb(0x21, 0x01); outb(0xA1, 0x01);
    outb(0x21, 0xFC); outb(0xA1, 0xFF);
    idt_set(32, (uint32_t)timer_handler_int, 0x08, 0x8E);
    idt_set(33, (uint32_t)keyboard_handler_int, 0x08, 0x8E);
    idt_load((uint32_t)&idtp);
    uint32_t d = 1193180 / 100;
    outb(0x43, 0x36); outb(0x40, d & 0xFF); outb(0x40, (d >> 8) & 0xFF);
    asm volatile("sti");
}

unsigned char kbd_n[128] = {0,27,'1','2','3','4','5','6','7','8','9','0','-','=','\b','\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',0,'a','s','d','f','g','h','j','k','l',';','\'','`',0,'\\','z','x','c','v','b','n','m',',','.','/',0,'*',0,' '};
unsigned char kbd_s[128] = {0,27,'!','@','#','$','%','^','&','*','(',')','_','+','\b','\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',0,'A','S','D','F','G','H','J','K','L',':','"','~',0,'|','Z','X','C','V','B','N','M','<','>','?',0,'*',0,' '};

void keyboard_handler_main(void) {
    if (inb(0x64) & 0x01) {
        uint8_t sc = inb(0x60);
        if (sc == 0x2A || sc == 0x36) shift_pressed = 1;
        else if (sc == 0xAA || sc == 0xB6) shift_pressed = 0;
        else if (sc == 0x3A) caps_lock = !caps_lock;
        else if (!(sc & 0x80) && sc < 128) {
            any_key = 1; last_scancode = sc;
            if (sc == 1) { esc_pressed = 1; outb(0x20, 0x20); return; }
            if (!edit_mode && !cmd_ready && sc >= 0x3B && sc <= 0x40) {
                const char* hk[] = {"help", "sysinfo", "gui", "preempt", "matrix", "clear"};
                const char* chosen = hk[sc - 0x3B];
                while (cmd_len > 0) { cmd_len--; term_putchar('\b'); }
                for (int k = 0; chosen[k]; k++) { cmd_buffer[cmd_len++] = chosen[k]; term_putchar(chosen[k]); }
                term_putchar('\n'); cmd_buffer[cmd_len] = 0; if (cmd_len > 0) { for (int k = 0; k <= cmd_len; k++) last_cmd[k] = cmd_buffer[k]; } cmd_ready = 1;
                outb(0x20, 0x20); return;
            }
            if (sc == 0x48 && !edit_mode && last_cmd[0]) {
                while (cmd_len > 0) { cmd_len--; term_putchar('\b'); }
                for (int k = 0; last_cmd[k]; k++) { cmd_buffer[cmd_len++] = last_cmd[k]; term_putchar(last_cmd[k]); }
                outb(0x20, 0x20); return;
            }
            char c = shift_pressed ? kbd_s[sc] : kbd_n[sc];
            if (caps_lock && !shift_pressed && c >= 'a' && c <= 'z') c -= 32;
            else if (caps_lock && shift_pressed && c >= 'A' && c <= 'Z') c += 32;
            if (c == '\n') {
                term_putchar('\n');
                if (!edit_mode) { cmd_buffer[cmd_len] = 0; if (cmd_len > 0) { for (int k = 0; k <= cmd_len; k++) last_cmd[k] = cmd_buffer[k]; } cmd_ready = 1; }
                else if (cmd_len < 511) { cmd_buffer[cmd_len++] = '\n'; }
            }
            else if (c == '\b' && cmd_len > 0) { cmd_len--; term_putchar('\b'); }
            else if (c && c != '\b' && cmd_len < CMD_MAX - 1) { cmd_buffer[cmd_len++] = c; term_putchar(c); }
        }
    }
    outb(0x20, 0x20);
}

void kernel_main(void) {
    gdt_install(); idt_install();
    term_clear();
    print_kovid_logo();
    term_color = 0x0E; term_print("Initializing Kernel Subsystems: [");
    term_color = 0x0A;
    for (int i = 0; i < 20; i++) { term_putchar('#'); sleep_ticks(2); }
    term_color = 0x0E; term_print("] 100%\n\n");
    beep(523, 6); beep(659, 6); beep(784, 10);
    term_color = 0x0F;
    term_print("Press [F1]-[F6] for instant actions, [Up Arrow] for history, or type below:\n\n");
    print_prompt();
    while (1) {
        if (cmd_ready) {
            execute_command(cmd_buffer);
            cmd_len = 0; cmd_ready = 0;
            print_prompt();
        }
        asm volatile("hlt");
    }
}
