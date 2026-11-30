#TARGET = mycalStatic2
#OBJS = main.c
#LIB_DIR = lib
#LIB_MYCAL = mycal
#LIB_TARGET = $(LIB_DIR)/libmycal.a
#LIB_OBJS = $(LIB_DIR)/plus.o $(LIB_DIR)/minus.o
#CC = aarch64-linux-gnu-gcc
#AR = aarch64-linux-gnu-ar
#CFLAGS = -c
#
#all: app
#	@echo "build finished!"
#
#app: $(LIB_DIR) $(OBJS) 
#	$(CC) -o $(TARGET) $(OBJS) -L$(LIB_DIR) -l$(LIB_MYCAL)
#
#app: $(LIB_DIR) $(OBJS)
#	$(CC) -o $(TARGET) $(OBJS) $(LIB_TARGET)
#
#$(LIB_DIR): $(LIB_OBJS)
#	$(AR) crv $(LIB_TARGET) $^
#
#%.o: %.c
#	$(CC) $(CFLAGS) -o $@ $< 
#
#clean:
#	@rm -f $(TARGET) $(LIB_TARGET) $(LIB_OBJS)
#	@echo "clean finished!"
#

TARGET = mycalStatic2
OBJS = main.o
LIB_DIR = lib
LIB_TARGET = $(LIB_DIR)/libmycal.a
LIB_OBJS = $(LIB_DIR)/plus.o $(LIB_DIR)/minus.o
CC = aarch64-linux-gnu-gcc
AR = aarch64-linux-gnu-ar
CFLAGS = -c

all: lib app
        @echo "build finished!"

lib: $(LIB_TARGET)

$(LIB_TARGET): $(LIB_OBJS)
        $(AR) crv $(LIB_TARGET) $^

app: $(TARGET)

$(TARGET): $(OBJS)
        $(CC) -o $(TARGET) $^ $(LIB_TARGET)
        
%.o: %.c
        $(CC) $(CFLAGS) -o $@ $<

clean:
        @rm -f $(TARGET) $(OBJS) $(LIB_TARGET) $(LIB_OBJS)
        @echo "clean finished!"
