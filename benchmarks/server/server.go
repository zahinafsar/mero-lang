package main

import (
	"encoding/json"
	"io"
	"net/http"
	"os"
	"runtime"
	"strconv"
)

type Item struct {
	Name  string  `json:"name"`
	Price float64 `json:"price"`
	Count float64 `json:"count"`
}

type Order struct {
	Id    float64 `json:"id"`
	Items []Item  `json:"items"`
}

type Reply struct {
	Id    float64 `json:"id"`
	Lines int     `json:"lines"`
	Total float64 `json:"total"`
}

func main() {
	threads, err := strconv.Atoi(os.Args[2])
	if err != nil {
		panic(err)
	}
	runtime.GOMAXPROCS(threads)
	http.HandleFunc("/order", func(writer http.ResponseWriter, request *http.Request) {
		body, err := io.ReadAll(request.Body)
		if err != nil {
			panic(err)
		}
		var order Order
		if err := json.Unmarshal(body, &order); err != nil {
			panic(err)
		}
		total := 0.0
		for _, item := range order.Items {
			total += item.Price * item.Count
		}
		data, err := json.Marshal(Reply{order.Id, len(order.Items), total})
		if err != nil {
			panic(err)
		}
		writer.Header().Set("content-type", "application/json")
		writer.Write(data)
	})
	http.HandleFunc("/", func(writer http.ResponseWriter, request *http.Request) {
		writer.Header().Set("content-type", "text/plain; charset=utf-8")
		io.WriteString(writer, "Hello, World!")
	})
	panic(http.ListenAndServe("127.0.0.1:"+os.Args[1], nil))
}
